#include <GxEPD2_BW.h>
#include <Fonts/FreeMonoBold9pt7b.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include "luconUkr8.h"
#include "utils.h"

// =====================================================================
// CONFIG – replace these with your own values
// =====================================================================
const char* ssid      = "YOUR_WIFI_SSID";
const char* password  = "YOUR_WIFI_PASSWORD";
const char* scriptURL =
  "YOUR_GOOGLE_SCRIPT_URL";
// Example of the URL:
// "https://script.google.com/macros/s/.../exec"

// Deep sleep configuration
#define uS_TO_S_FACTOR 1000000ULL
#define MAX_SLEEP_HOURS 24

// =====================================================================
// DISPLAY
// =====================================================================
#define EPD_CS   5
#define EPD_DC   17
#define EPD_RST  16
#define EPD_BUSY 4
#define EPD_SCK  18
#define EPD_MOSI 23

GxEPD2_BW<GxEPD2_371, GxEPD2_371::HEIGHT>
  display(GxEPD2_371(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));

// =====================================================================
// EMOJI / GARBAGE STRIP
// =====================================================================
static uint32_t _decodeUtf8(const String& s, int& i) {
  uint8_t c = (uint8_t)s[i];
  if (c < 0x80)                                 { i++;    return c; }
  if ((c&0xE0)==0xC0 && i+1<(int)s.length())   { uint32_t r=((c&0x1F)<<6)|((uint8_t)s[i+1]&0x3F); i+=2; return r; }
  if ((c&0xF0)==0xE0 && i+2<(int)s.length())   { uint32_t r=((c&0x0F)<<12)|(((uint8_t)s[i+1]&0x3F)<<6)|((uint8_t)s[i+2]&0x3F); i+=3; return r; }
  if ((c&0xF8)==0xF0 && i+3<(int)s.length())   { i+=4; return 0xFFFD; }
  i++; return 0xFFFD;
}

String stripEmoji(const String& s) {
  String out; int i = 0;
  while (i < (int)s.length()) {
    int p = i;
    uint32_t cp = _decodeUtf8(s, i);
    if ((cp >= 0x20 && cp <= 0x7E) || (cp >= 0x0400 && cp <= 0x04FF))
      for (int j = p; j < i; j++) out += s[j];
  }
  return out;
}

// =====================================================================
// TEXT HELPERS
// =====================================================================
inline void ukrPrint(const String& s) {
  display.print(String(Utf8win1251(s.c_str())));
}

int textWidth(const String& s) {
  int16_t x1, y1; uint16_t w, h;
  display.getTextBounds(String(Utf8win1251(s.c_str())), 0, 100, &x1, &y1, &w, &h);
  return (int)w;
}

// =====================================================================
// CALENDAR DATA
// =====================================================================
#define MAX_EV 5
struct DayInfo { bool isHoliday; bool hasOther; };
DayInfo monthDays[31];

String todayHolidays[MAX_EV], todayOthers[MAX_EV];
String nextHolidays[MAX_EV],  nextOthers[MAX_EV];
int todayHC=0, todayOC=0, nextHC=0, nextOC=0;

String todayDateStr;
int nextDay=0, nextMonth=0;

// =====================================================================
// CALENDAR HELPERS
// =====================================================================
int daysInMonth(int y, int m) {
  if (m==2) return ((y%4==0&&y%100!=0)||(y%400==0)) ? 29 : 28;
  if (m==4||m==6||m==9||m==11) return 30;
  return 31;
}

int firstWeekday(int y, int m) {
  struct tm t={0}; t.tm_year=y-1900; t.tm_mon=m-1; t.tm_mday=1;
  mktime(&t); return (t.tm_wday+6)%7;
}

// =====================================================================
// DRAWING HELPERS - WITH PROPER ROUNDED CORNERS
// =====================================================================
const uint8_t bayer2x2[2][2] = {{0,1},{1,0}};

bool inRoundedRect(int px, int py, int w, int h, int r) {
  if (px < 0 || px >= w || py < 0 || py >= h) return false;
  if (r > w/2) r = w/2;
  if (r > h/2) r = h/2;
  if (r < 1) return true;

  bool inLeft = px < r;
  bool inRight = px >= w - r;
  bool inTop = py < r;
  bool inBottom = py >= h - r;

  if (!inLeft && !inRight) return true;
  if (!inTop && !inBottom) return true;

  int cx, cy;
  if (inLeft && inTop) { cx = r; cy = r; }
  else if (inRight && inTop) { cx = w - r - 1; cy = r; }
  else if (inLeft && inBottom) { cx = r; cy = h - r - 1; }
  else { cx = w - r - 1; cy = h - r - 1; }

  int dx = px - cx;
  int dy = py - cy;
  return (dx*dx + dy*dy < r*r);
}

void ditheredRR(int x, int y, int w, int h, int r, 
                const uint8_t p[2][2], uint16_t sc, uint16_t dc) {
  if (r > w/2) r = w/2;
  if (r > h/2) r = h/2;
  for (int py = 0; py < h; py++) {
    for (int px = 0; px < w; px++) {
      if (inRoundedRect(px, py, w, h, r)) {
        display.drawPixel(x + px, y + py, p[py % 2][px % 2] ? dc : sc);
      }
    }
  }
}

void solidRR(int x, int y, int w, int h, int r, bool fill, uint16_t c) {
  if (fill) {
    display.fillRoundRect(x, y, w, h, r, c);
  } else {
    display.drawRoundRect(x, y, w, h, r, c);
  }
}

// =====================================================================
// SMART EVENT PRINTER
// =====================================================================
void printEvents(int bx, int by, int bw, int bh, int lh,
                 String hols[], int hc, String oths[], int oc) {
  String ev[MAX_EV*2]; int ec=0;
  for (int i=0;i<hc&&ec<MAX_EV*2;i++) ev[ec++] = ">" + stripEmoji(hols[i]);
  for (int i=0;i<oc&&ec<MAX_EV*2;i++) ev[ec++] = ">" + stripEmoji(oths[i]);
  int total = hc + oc;

  if (total == 1) {
    String text = ev[0];
    int maxLines = bh / lh;
    int start = 0, len = text.length(), curY = by;
    for (int line=0; line<maxLines && start<len; line++) {
      int end = start;
      while (end < len) {
        String cand = text.substring(start, end+1);
        if (textWidth(cand) > bw) break;
        end++;
      }
      if (end < len && line < maxLines - 1) {
        int breakAt = end;
        while (breakAt > start && text[breakAt-1] != ' ') breakAt--;
        if (breakAt > start) end = breakAt;
      }
      bool last = (line == maxLines-1);
      String seg;
      if (last && end < len) {
        while (end > start && textWidth(text.substring(start,end)+"..") > bw) end--;
        seg = text.substring(start,end) + "..";
      } else {
        seg = text.substring(start,end);
      }
      display.setCursor(bx, curY);
      ukrPrint(seg);
      curY += lh;
      start = end;
      while (start < len && text[start] == ' ') start++;
    }
  } else {
    int curY = by;
    for (int i=0; i<ec; i++) {
      if (curY + lh > by + bh) break;
      String t = ev[i];
      while (t.length()>1 && textWidth(t) > bw)
        t = t.substring(0, t.length()-1);
      if (t.length() < ev[i].length()) {
        while (t.length()>1 && textWidth(t+"..") > bw)
          t = t.substring(0, t.length()-1);
        t += "..";
      }
      display.setCursor(bx, curY);
      ukrPrint(t);
      curY += lh;
    }
  }
}

// =====================================================================
// FETCH CALENDAR DATA WITH RETRY
// =====================================================================
bool fetchCalendarData(int year, int month) {
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(10000);
  String url = String(scriptURL)+"?year="+year+"&month="+month;

  int attempts = 0, maxAttempts = 2, code = 0;
  String payload;

  while (attempts < maxAttempts) {
    attempts++;
    Serial.println("GET " + url + " (attempt " + String(attempts) + "/" + String(maxAttempts) + ")");
    http.begin(url);
    http.addHeader("Accept","application/json");
    code = http.GET();

    if (code==302) {
      String loc=http.getLocation();
      http.end();
      http.begin(loc);
      code=http.GET();
    }

    if (code == 200) {
      payload = http.getString();
      http.end();
      break;
    }

    http.end();
    Serial.println("HTTP fail: " + String(code));
    if (attempts < maxAttempts) delay(2000);
  }

  if (code != 200) {
    Serial.println("All attempts failed");
    return false;
  }

  DynamicJsonDocument doc(8192);
  if (deserializeJson(doc,payload)) {
    Serial.println("JSON fail");
    return false;
  }

  todayDateStr = doc["today"].as<String>();
  Serial.println("Today: "+todayDateStr);

  for (int i=0;i<31;i++) { monthDays[i].isHoliday=false; monthDays[i].hasOther=false; }
  todayHC=todayOC=nextHC=nextOC=0;
  nextDay=0; nextMonth=0;

  int todayD = atoi(todayDateStr.c_str()+8);
  int todayM = atoi(todayDateStr.c_str()+5);

  for (JsonObject day : doc["days"].as<JsonArray>()) {
    const char* ds = day["date"];
    int d=atoi(ds+8), m=atoi(ds+5);
    if (d<1||d>31) continue;
    JsonArray hol=day["holidayEvents"], oth=day["otherEvents"];
    monthDays[d-1].isHoliday = hol.size()>0;
    monthDays[d-1].hasOther  = oth.size()>0;
    if (todayDateStr==ds) {
      for (JsonString s:hol) if(todayHC<MAX_EV) todayHolidays[todayHC++]=s.c_str();
      for (JsonString s:oth) if(todayOC<MAX_EV) todayOthers  [todayOC++]=s.c_str();
    }
    bool after = (m>todayM)||(m==todayM&&d>todayD);
    if (after && (hol.size()+oth.size())>0 && nextDay==0) {
      nextDay=d; nextMonth=m;
      for (JsonString s:hol) if(nextHC<MAX_EV) nextHolidays[nextHC++]=s.c_str();
      for (JsonString s:oth) if(nextOC<MAX_EV) nextOthers  [nextOC++]=s.c_str();
    }
  }
  Serial.printf("Today %d+%d  |  Next %02d.%02d  %d+%d\\n",
    todayHC,todayOC,nextDay,nextMonth,nextHC,nextOC);
  return true;
}

// =====================================================================
// SLEEP CALCULATION
// =====================================================================
uint64_t calculateSleepSeconds() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    Serial.println("Failed to get time, sleeping for 1 hour");
    return 3600;
  }
  
  int currentHour = timeinfo.tm_hour;
  int currentMin = timeinfo.tm_min;
  int currentSec = timeinfo.tm_sec;
  int secondsUntilMidnight = (23 - currentHour) * 3600 + (59 - currentMin) * 60 + (60 - currentSec);
  secondsUntilMidnight += 30;  // small buffer
  
  Serial.printf("Current time: %02d:%02d:%02d\\n", currentHour, currentMin, currentSec);
  Serial.printf("Sleeping for %d seconds (%.2f hours) until midnight\\n", 
                secondsUntilMidnight, secondsUntilMidnight / 3600.0);
  return secondsUntilMidnight;
}

// =====================================================================
// DRAW
// =====================================================================
void drawUI(const char* monthName, int year, int monthNum, int todayDay) {
  display.setRotation(3);
  display.setFullWindow();
  display.firstPage();

  const int DW = display.width();
  const int DH = display.height();

  const int CELL_W  = 28;
  const int CELL_H  = 26;
  const int CAL_X   = 6;
  const int CAL_Y   = 4;

  const int PNL_MARGIN = 4;
  const int PNL_X   = CAL_X + 7*CELL_W + 8;
  const int PNL_W   = DW - PNL_X - 5;
  const int PNL_Y   = PNL_MARGIN;
  const int PNL_H   = DH - (PNL_MARGIN * 2);
  const int HALF    = PNL_H / 2;

  const int LBL_FONT_H = 10;
  const int BODY_LH    = 11;
  const int PAD_X      = 5;
  const int PAD_Y      = 4;
  const int CNT_X      = PNL_X + PAD_X + 1;
  const int CNT_W      = PNL_W - PAD_X*2 - 2;
  const int LABEL_LINE_GAP = 4;
  const int BODY_Y_OFF = PAD_Y + LBL_FONT_H + LABEL_LINE_GAP + 2 + PAD_Y;
  const int BODY_H     = HALF - BODY_Y_OFF - PAD_Y;

  int daysInCur  = daysInMonth(year, monthNum);
  int fwd        = firstWeekday(year, monthNum);
  int prevM      = (monthNum==1)?12:monthNum-1;
  int prevY      = (monthNum==1)?year-1:year;
  int daysInPrev = daysInMonth(prevY, prevM);

  const int HDR_BASE  = CAL_Y + 12;
  const int SEP_Y     = CAL_Y + 20;
  const int GRID_Y0   = SEP_Y + 14;

  do {
    display.fillScreen(GxEPD_BLACK);

    // Header
    display.setFont(&FreeMonoBold9pt7b);
    display.setTextColor(GxEPD_WHITE);
    display.setCursor(CAL_X, HDR_BASE);
    display.print("[ "); display.print(monthName);
    display.print(" / ");  display.print(year); display.print(" ]");

    display.drawFastHLine(CAL_X, SEP_Y, 7*CELL_W, GxEPD_WHITE);

    const char* dn[] = {"M","T","W","T","F","S","S"};
    display.setFont(nullptr);
    for (int i=0;i<7;i++) {
      display.setTextColor(GxEPD_WHITE);
      display.setCursor(CAL_X + 4 + i*CELL_W, SEP_Y+10);
      display.print(dn[i]);
    }

    // Grid cells
    for (int row=0;row<6;row++) for (int col=0;col<7;col++) {
      int cellX = CAL_X + col*CELL_W;
      int off = row*7 + col - fwd;
      int dn2; bool cur;
      if      (off<0)         { dn2=daysInPrev+off+1; cur=false; }
      else if (off<daysInCur) { dn2=off+1;            cur=true;  }
      else                    { dn2=off-daysInCur+1;  cur=false; }

      bool isToday  = cur && (dn2==todayDay);
      bool hasOther = cur && monthDays[dn2-1].hasOther;

      display.setFont(&FreeMonoBold9pt7b);
      
      int16_t x1, y1; uint16_t textW, textH;
      String numStr = String(dn2);
      display.getTextBounds(numStr, 0, 0, &x1, &y1, &textW, &textH);
      
      int cellTop = GRID_Y0 + row*CELL_H;
      int numX   = cellX + (CELL_W - 2 - textW) / 2 - x1;
      int numY   = cellTop + (CELL_H - 1 + textH) / 2;
      
      int bgPadding = 2;
      int bgW = textW + bgPadding * 2;
      int bgH = textH + bgPadding * 2;
      int bgX = cellX + (CELL_W - 2 - bgW) / 2;
      int bgY = cellTop + (CELL_H - 1 - bgH) / 2;
      int br = 3;

      if (!cur) {
        ditheredRR(bgX, bgY, bgW, bgH, br, bayer2x2, GxEPD_WHITE, GxEPD_BLACK);
        display.setTextColor(GxEPD_BLACK);
      } else if (isToday) {
        solidRR(bgX, bgY, bgW, bgH, br, true, GxEPD_WHITE);
        display.setTextColor(GxEPD_BLACK);
      } else {
        display.setTextColor(GxEPD_WHITE);
      }

      display.setCursor(numX, numY);
      display.print(dn2);

      if (hasOther) {
        uint16_t dc = isToday ? GxEPD_BLACK : GxEPD_WHITE;
        int dotX = cellX + CELL_W - 2 - 8;
        int dotY = cellTop + 2;
        display.fillCircle(dotX + 2, dotY + 2, 2, dc);
      }
    }

    // Right panel
    solidRR(PNL_X, PNL_Y, PNL_W, PNL_H, 4, false, GxEPD_WHITE);
    display.drawFastHLine(PNL_X, PNL_Y+HALF, PNL_W, GxEPD_WHITE);
    display.drawPixel(PNL_X+3,      PNL_Y+3,       GxEPD_WHITE);
    display.drawPixel(PNL_X+PNL_W-4,PNL_Y+3,       GxEPD_WHITE);
    display.drawPixel(PNL_X+3,      PNL_Y+PNL_H-4, GxEPD_WHITE);
    display.drawPixel(PNL_X+PNL_W-4,PNL_Y+PNL_H-4, GxEPD_WHITE);

    // TODAY half
    bool todayHasEv = (todayHC+todayOC)>0;
    int  tHalfTop   = PNL_Y;

    display.setFont(&luconUkr8);
    display.setTextColor(GxEPD_WHITE);
    display.setCursor(CNT_X, tHalfTop + PAD_Y + LBL_FONT_H);
    display.print(">today");
    int underlineY = tHalfTop + PAD_Y + LBL_FONT_H + LABEL_LINE_GAP;
    display.drawFastHLine(PNL_X+1, underlineY, PNL_W-2, GxEPD_WHITE);

    int tBodyY = tHalfTop + BODY_Y_OFF + BODY_LH;
    if (!todayHasEv) {
      display.setFont(&luconUkr8);
      display.setTextColor(GxEPD_WHITE);
      display.setCursor(CNT_X, tBodyY);
      display.print("-- NO SIGNAL --");
      display.setCursor(CNT_X, tBodyY + LBL_FONT_H + 2);
      display.print("STANDBY_MODE..");
    } else {
      display.setFont(&luconUkr8);
      display.setTextColor(GxEPD_WHITE);
      printEvents(CNT_X, tBodyY, CNT_W, BODY_H, BODY_LH,
                  todayHolidays, todayHC, todayOthers, todayOC);
    }

    // NEXT EVENT half
    bool nextHasEv = (nextHC+nextOC)>0;
    int  nHalfTop  = PNL_Y + HALF;

    display.setFont(&luconUkr8);
    display.setTextColor(GxEPD_WHITE);
    display.setCursor(CNT_X, nHalfTop + PAD_Y + LBL_FONT_H);
    if (nextDay>0) {
      char lbl[20]; snprintf(lbl,sizeof(lbl),">next %02d.%02d",nextDay,nextMonth);
      display.print(lbl);
    } else {
      display.print(">next --:--");
    }
    int nUnderlineY = nHalfTop + PAD_Y + LBL_FONT_H + LABEL_LINE_GAP;
    display.drawFastHLine(PNL_X+1, nUnderlineY, PNL_W-2, GxEPD_WHITE);

    int nBodyY = nHalfTop + BODY_Y_OFF + BODY_LH;
    if (!nextHasEv) {
      display.setFont(&luconUkr8);
      display.setTextColor(GxEPD_WHITE);
      display.setCursor(CNT_X, nBodyY);
      display.print("-- NO SIGNAL --");
      display.setCursor(CNT_X, nBodyY + LBL_FONT_H + 2);
      display.print("CLEAR SKY AHEAD");
    } else {
      display.setFont(&luconUkr8);
      display.setTextColor(GxEPD_WHITE);
      int nBodyH = HALF - BODY_Y_OFF - PAD_Y;
      printEvents(CNT_X, nBodyY, CNT_W, nBodyH, BODY_LH,
                  nextHolidays, nextHC, nextOthers, nextOC);
    }

    // Footer
    display.setFont(nullptr);
    display.setTextColor(GxEPD_WHITE);
    display.setTextWrap(true);
    display.setCursor(CAL_X, DH - 16);
    display.print("UNIT-371 // SYS:OK // HIBERNATE");

  } while (display.nextPage());
}

// =====================================================================
// SETUP
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\\nUNIT-371 BOOT");

  esp_sleep_wakeup_cause_t wakeup_reason = esp_sleep_get_wakeup_cause();
  if (wakeup_reason == ESP_SLEEP_WAKEUP_TIMER) {
    Serial.println("Woke up from deep sleep (timer)");
  } else if (wakeup_reason == ESP_SLEEP_WAKEUP_EXT0) {
    Serial.println("Woke up from deep sleep (external)");
  } else {
    Serial.println("Fresh boot / reset");
  }

  WiFi.begin(ssid, password);
  Serial.print("WiFi");
  for (int i=0;i<30&&WiFi.status()!=WL_CONNECTED;i++) { delay(500); Serial.print("."); }
  if (WiFi.status()!=WL_CONNECTED) {
    Serial.println("\\nWIFI FAIL - will retry after sleep");
    uint64_t sleepTime = 3600;
    Serial.printf("Sleeping for %llu seconds\\n", sleepTime);
    esp_sleep_enable_timer_wakeup(sleepTime * uS_TO_S_FACTOR);
    esp_deep_sleep_start();
  }
  Serial.println(" OK  "+WiFi.localIP().toString());

  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   // adjust to your timezone
  tzset();
  configTime(0, 0, "pool.ntp.org", "time.nist.gov", "europe.pool.ntp.org");
  Serial.print("NTP");
  struct tm ti; memset(&ti,0,sizeof(ti));
  for (int i=0;i<60&&!getLocalTime(&ti);i++) { delay(500); Serial.print("."); }
  Serial.println();
  if (ti.tm_year<100) {
    Serial.println("NTP FAIL - will retry after sleep");
    uint64_t sleepTime = 3600;
    Serial.printf("Sleeping for %llu seconds\\n", sleepTime);
    esp_sleep_enable_timer_wakeup(sleepTime * uS_TO_S_FACTOR);
    esp_deep_sleep_start();
  }

  int Y=ti.tm_year+1900, M=ti.tm_mon+1, D=ti.tm_mday;
  Serial.printf("DATE %d-%02d-%02d\\n", Y, M, D);

  bool fetchSuccess = fetchCalendarData(Y, M);
  if (!fetchSuccess) {
    Serial.println("Calendar fetch failed - displaying empty state");
    todayHC=todayOC=nextHC=nextOC=0;
    nextDay=0; nextMonth=0;
  }

  SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
  display.init(115200);

  const char* months[] = {
    "JANUARY","FEBRUARY","MARCH","APRIL","MAY","JUNE",
    "JULY","AUGUST","SEPTEMBER","OCTOBER","NOVEMBER","DECEMBER"
  };
  drawUI(months[M-1], Y, M, D);
  display.powerOff();
  Serial.println("DONE // HIBERNATE");

  uint64_t sleepSeconds = calculateSleepSeconds();
  Serial.printf("Entering deep sleep for %llu seconds\\n", sleepSeconds);
  esp_sleep_enable_timer_wakeup(sleepSeconds * uS_TO_S_FACTOR);
  esp_deep_sleep_start();
}

void loop() {
  // Never reached
}