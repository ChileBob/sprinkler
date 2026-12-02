#include <Arduino.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <AsyncTCP.h>
#include <ArduinoJson.h>
#include "DHT.h"
#include "time.h"
#include <Wire.h>
#include <string.h>

#define DHTPIN 4
#define DHTTYPE DHT22

// NTP servers
const char* ntpServer[3] = {"pool.ntp.org", "time.google.com", "time.nist.gov"};

// Timezone setting (Chile) - in hours
const int gmtOffset_hours = -3;

// Set to 1 if Daylight Savings applies
const int daylightSavings = 0;

// digital output pins for sprinkler relays/solenoids
int sprinklerPin[] = {18, 19, 32, 33, 23, 25, 26, 27};

// TODO: Cant use GPIO 21 or 22, they're I2C & needed for other devices

// initial state for sprinklers is ALL OFF
int sprinklerState[] = {0,0,0,0,0,0,0,0};

// DHT22 temperature & humidity sensor
DHT dht(DHTPIN, DHTTYPE);
float temperature;
float humidity;

// Configuration flags
bool testPatternEnabled = true;  // Set to false for production

// wifi network (STA) configs - increased buffer size to 32 bytes for security
char wifiSSID[32] = "Canis Minor";
char wifiPassword[32] = "sethimoose";

// loop/cycle counter, 1 second increment, resets every hour
int loopCounter = 0;

// connection status, 1 = connected
int wifiConnected = 0;
int dhtConnected = 0;
int ntpConnected = 0;

// wifi hotspot for configuration (AP Mode)
const char* ap_ssid = "Irrigation Controller";
const char* ap_password = "itsasecret";

// Start webserver
AsyncWebServer server(80);

// Start websocket endpoint
AsyncWebSocket ws("/ws");

int led = 0;

const char index_html[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html>
<head>
  <title>ESP32 Irrigation Controller</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    body { font-family: Arial, sans-serif; max-width: 600px; margin: auto; padding: 20px; }
    .nav-links { display: flex; gap: 10px; margin-bottom: 20px; }
    .nav-links a { text-decoration: none; color: #4CAF50; font-weight: bold; }
    .nav-links a:hover { text-decoration: underline; }
    .datetime-card { 
      position: fixed; 
      bottom: 5px; 
      left: 50%; 
      transform: translateX(-50%); 
      font-size: 1em; 
      color: black;
      padding: 10px 20px; 
      background-color: #f0f0f0; 
      border-radius: 8px; 
      box-shadow: 0 2px 8px rgba(0,0,0,0.2);
      text-align: center;
      min-width: 300px;
    }
  </style>
</head>
<body>
<h2>Irrigation Controller</h2>

<div class="nav-links">
  <a href="/">Home</a>
  <a href="/wifi_config">WiFi</a>
  <a href="/time_config">Time</a>
</div>

<div class="datetime-card" id="datetime">Loading time...</div>

<div id="sprinkler-controls" style="margin-top: 20px;">
  <h3>Sprinkler Controls</h3>
  <div style="display: flex; gap: 10px; flex-wrap: wrap;">
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_0"> Sprinkler 0
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_1"> Sprinkler 1
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_2"> Sprinkler 2
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_3"> Sprinkler 3
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_4"> Sprinkler 4
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_5"> Sprinkler 5
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_6"> Sprinkler 6
    </label>
    <label style="display: flex; align-items: center; gap: 5px; margin: 5px 0;">
      <input type="checkbox" id="sprinkler_7"> Sprinkler 7
    </label>
  </div>
</div>

<script>
  const ws = new WebSocket('ws://' + location.hostname + '/ws');

  ws.onopen = () => console.log("Connected to websocket");

  ws.onmessage = (event) => {
    const data = JSON.parse(event.data);

    if (data.endpoint === "/datetime") {
      document.getElementById("datetime").innerText = data.value;
    }
    else if (data.endpoint === "/status") {
      // Status updates handled separately
    }
    else if (data.endpoint === "/sprinkler") {
      // Update sprinkler checkbox UI when receiving state changes from other clients
      const checkbox = document.getElementById(`sprinkler_${data.sprinkler}`);
      if (checkbox) {
        checkbox.checked = data.state === 1;
      }
    }
  };

  // Poll for datetime every second if websocket is not connected
  function pollDateTime() {
    fetch('/datetime')
      .then(response => response.json())
      .then(data => {
        document.getElementById("datetime").innerText = data.value;
      })
      .catch(err => console.error("DateTime poll failed:", err));
  }

  // Start polling immediately and then every second
  pollDateTime();
  setInterval(pollDateTime, 1000);

  // Sprinkler checkboxes - toggle sprinklers 0-7
  function sprinklerSet(sprinkler, state) {
    ws.send(JSON.stringify({ endpoint: "/sprinkler", payload: { sprinkler, state } }));
  }

  // Attach event listeners to checkboxes
  for (let i = 0; i < 8; i++) {
    const checkbox = document.getElementById(`sprinkler_${i}`);
    if (checkbox) {
      checkbox.addEventListener('change', (e) => {
        sprinklerSet(i, e.target.checked ? 1 : 0);
      });
    }
  }
</script>
</body>
</html>  
)rawliteral";

const char wifi_config_html[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html>
<head>
  <title>WiFi Configuration</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    body { font-family: Arial, sans-serif; max-width: 600px; margin: auto; padding: 20px; }
    .nav-links { display: flex; gap: 10px; margin-bottom: 20px; }
    .nav-links a { text-decoration: none; color: #4CAF50; font-weight: bold; }
    .nav-links a:hover { text-decoration: underline; }
    .form-group { margin-bottom: 15px; }
    label { display: block; margin-bottom: 5px; font-weight: bold; }
    input[type="text"], input[type="password"] { width: 100%; padding: 8px; box-sizing: border-box; }
    button { background-color: #4CAF50; color: white; padding: 10px 20px; border: none; cursor: pointer; margin-right: 10px; }
    button:hover { background-color: #45a049; }
    .status { margin-top: 20px; padding: 10px; background-color: #f0f0f0; border-radius: 5px; }
    .datetime-card { 
      position: fixed; 
      bottom: 5px; 
      left: 50%; 
      transform: translateX(-50%); 
      font-size: 1em; 
      color: black;
      padding: 10px 20px; 
      background-color: #f0f0f0; 
      border-radius: 8px; 
      box-shadow: 0 2px 8px rgba(0,0,0,0.2);
      text-align: center;
      min-width: 300px;
    }
  </style>
</head>
<body>
<h2>WiFi Configuration</h2>

<div class="nav-links">
  <a href="/">Home</a>
  <a href="/wifi_config">WiFi</a>
  <a href="/time_config">Time</a>
</div>

<div class="form-group">
  <label for="wifiSSID">WiFi SSID:</label>
  <input type="text" id="wifiSSID" name="wifiSSID" value="Canis Minor">
</div>

<div class="form-group">
  <label for="wifiPassword">WiFi Password:</label>
  <input type="password" id="wifiPassword" name="wifiPassword" value="sethimoose">
</div>

<button onclick="updateWifiSettings()">Save WiFi Settings</button>

<p>Status: <span id="statusText">Initializing...</span></p>

<div class="datetime-card" id="datetime">Loading time...</div>

<script>
  const ws = new WebSocket('ws://' + location.hostname + '/ws');

  ws.onopen = () => console.log("Connected to websocket");

  ws.onmessage = (event) => {
    const data = JSON.parse(event.data);

    if (data.endpoint === "/wifi") {
      document.getElementById("statusText").innerText = "WiFi settings updated: " + data.value;
    }
    else if (data.endpoint === "/status") {
      document.getElementById("statusText").innerText = data.value;
    }
    else if (data.endpoint === "/datetime") {
      document.getElementById("datetime").innerText = data.value;
    }
  };

  function updateWifiSettings() {
    const ssid = document.getElementById("wifiSSID").value;
    const password = document.getElementById("wifiPassword").value;
    
    ws.send(JSON.stringify({ endpoint: "/wifi", payload: { ssid, password } }));
  }

  // Poll status every 5 seconds to update the UI
  function pollStatus() {
    fetch('/status')
      .then(response => response.json())
      .then(data => {
        if (data.connected) {
          document.getElementById("statusText").innerText = "Connected - IP: " + data.ip;
        } else {
          document.getElementById("statusText").innerText = "Not connected to WiFi";
        }
      })
      .catch(err => console.error("Status poll failed:", err));
  }

  // Poll datetime every second
  function pollDateTime() {
    fetch('/datetime')
      .then(response => response.json())
      .then(data => {
        document.getElementById("datetime").innerText = data.value;
      })
      .catch(err => console.error("DateTime poll failed:", err));
  }

  // Start polling immediately and then every second
  pollStatus();
  setInterval(pollStatus, 5000);
  pollDateTime();
  setInterval(pollDateTime, 1000);
</script>
</body>
</html>  
)rawliteral";

const char time_config_html[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html>
<head>
  <title>Time Configuration</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    body { font-family: Arial, sans-serif; max-width: 600px; margin: auto; padding: 20px; }
    .nav-links { display: flex; gap: 10px; margin-bottom: 20px; }
    .nav-links a { text-decoration: none; color: #4CAF50; font-weight: bold; }
    .nav-links a:hover { text-decoration: underline; }
    .form-group { margin-bottom: 15px; }
    label { display: block; margin-bottom: 5px; font-weight: bold; }
    input[type="number"] { width: 100%; padding: 8px; box-sizing: border-box; }
    button { background-color: #4CAF50; color: white; padding: 10px 20px; border: none; cursor: pointer; margin-right: 10px; }
    button:hover { background-color: #45a049; }
    .status { margin-top: 20px; padding: 10px; background-color: #f0f0f0; border-radius: 5px; }
    .datetime-display { font-size: 1.2em; margin-bottom: 15px; padding: 10px; background-color: #e8f4e8; border-radius: 5px; }
    .datetime-card { 
      position: fixed; 
      bottom: 5px; 
      left: 50%; 
      transform: translateX(-50%); 
      font-size: 1em; 
      color: black;
      padding: 10px 20px; 
      background-color: #f0f0f0; 
      border-radius: 8px; 
      box-shadow: 0 2px 8px rgba(0,0,0,0.2);
      text-align: center;
      min-width: 300px;
    }
  </style>
</head>
<body>
<h2>Time Configuration</h2>

<div class="nav-links">
  <a href="/">Home</a>
  <a href="/wifi_config">WiFi</a>
  <a href="/time_config">Time</a>
</div>

<div class="form-group">
  <label for="year">Year:</label>
  <input type="number" id="year" name="year" min="2000" max="2100" value="">
</div>

<div class="form-group">
  <label for="month">Month (1-12):</label>
  <input type="number" id="month" name="month" min="1" max="12" value="">
</div>

<div class="form-group">
  <label for="day">Day (1-31):</label>
  <input type="number" id="day" name="day" min="1" max="31" value="">
</div>

<div class="form-group">
  <label for="hour">Hour (0-23):</label>
  <input type="number" id="hour" name="hour" min="0" max="23" value="">
</div>

<div class="form-group">
  <label for="minute">Minute (0-59):</label>
  <input type="number" id="minute" name="minute" min="0" max="59" value="">
</div>

<div class="form-group">
  <label for="gmtOffset">GMT Offset (hours, e.g., -3 for Chile):</label>
  <input type="number" id="gmtOffset" name="gmtOffset" value="-3">
</div>

<button onclick="saveTimeSettings()">Save Time Settings</button>

<div class="datetime-card" id="datetime">Loading time...</div>

<script>
  const ws = new WebSocket('ws://' + location.hostname + '/ws');

  ws.onopen = () => console.log("Connected to websocket");

  ws.onmessage = (event) => {
    const data = JSON.parse(event.data);

    if (data.endpoint === "/time") {
      // Time was saved, reload current time into fields
      loadCurrentTime();
    }
    else if (data.endpoint === "/datetime") {
      document.getElementById("datetime").innerText = data.value;
    }
  };

  function saveTimeSettings() {
    const year = parseInt(document.getElementById("year").value);
    const month = parseInt(document.getElementById("month").value);
    const day = parseInt(document.getElementById("day").value);
    const hour = parseInt(document.getElementById("hour").value);
    const minute = parseInt(document.getElementById("minute").value);
    const gmtOffsetHours = parseInt(document.getElementById("gmtOffset").value);

    ws.send(JSON.stringify({ 
      endpoint: "/time", 
      payload: { year, month, day, hour, minute, gmtOffset: gmtOffsetHours } 
    }));
  }

  // Poll datetime every second to update the display
  function pollDateTime() {
    fetch('/datetime')
      .then(response => response.json())
      .then(data => {
        document.getElementById("datetime").innerText = data.value;
      })
      .catch(err => console.error("DateTime poll failed:", err));
  }

  // Start polling immediately and then every second
  pollDateTime();
  setInterval(pollDateTime, 1000);

  // Load current system time into input fields when page loads
  function loadCurrentTime() {
    fetch('/datetime')
      .then(response => response.json())
      .then(data => {
        const now = new Date(data.value);
        document.getElementById("year").value = now.getFullYear();
        document.getElementById("month").value = String(now.getMonth() + 1).padStart(2, '0');
        document.getElementById("day").value = String(now.getDate()).padStart(2, '0');
        document.getElementById("hour").value = String(now.getHours()).padStart(2, '0');
        document.getElementById("minute").value = String(now.getMinutes()).padStart(2, '0');
      })
      .catch(err => console.error("Failed to load current time:", err));
  }

  // Load current time on page load
  loadCurrentTime();
</script>
</body>
</html>  
)rawliteral";

// Handle incoming WebSocket messages and route by "endpoint"
void handleWebSocketMessage(void *arg, uint8_t *data, size_t len) {
  AwsFrameInfo *info = (AwsFrameInfo*)arg;
  if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
    
    // Single JsonDocument reused for all routes to prevent memory leaks
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, data, len);
    if (error) return;

    const char* endpoint = doc["endpoint"];

    // Route 1: Sprinkler control
    if (strcmp(endpoint, "/sprinkler") == 0) {

      int sprinkler = doc["payload"]["sprinkler"];
      int state = doc["payload"]["state"];

      // Validate sprinkler index bounds (0-7)
      if (sprinkler < 0 || sprinkler >= 8) {
        Serial.println("Sprinkler index out of bounds");
        JsonDocument response;
        response["endpoint"] = "/sprinkler";
        response["error"] = "Invalid sprinkler index. Must be 0-7.";
        
        String output;
        serializeJson(response, output);
        ws.textAll(output);
        return;
      }

      Serial.print("Sprinkler ");
      Serial.print(sprinkler);
      Serial.print(" set to ");
      Serial.println(state);

      sprinklerSet(sprinkler, state);

      JsonDocument response;
      response["endpoint"] = "/sprinkler";
      response["sprinkler"] = sprinkler;
      response["state"] = state;

      String output;
      serializeJson(response, output);
      ws.textAll(output); // Broadcasts update to all connected clients
    }

    // Route 2: Equivalent to POST /led
    else if (strcmp(endpoint, "/led") == 0) {
      Serial.print ("switching LED : ");
      Serial.println(led);

      JsonDocument response;
      response["endpoint"] = "/led";
      response["state"] = led;

      String output;
      serializeJson(response, output);
      ws.textAll(output); // Broadcasts update to all connected clients
    }
    
    // Route 2: Equivalent to GET /sensor
    else if (strcmp(endpoint, "/sensor") == 0) {

      Serial.println("sensor data requested");

      JsonDocument response;
      response["endpoint"] = "/sensor";
      response["value"] = temperature;                  // DHT temperature
      
      String output;
      serializeJson(response, output);
      ws.textAll(output);
    }

    // Route 3: Update WiFi credentials
    else if (strcmp(endpoint, "/wifi") == 0) {
      
      Serial.println("WiFi settings update requested");

      // update wifi credentials with length validation (max 16 chars each)
      const char* wifiSSID = doc["payload"]["ssid"];
      const char* wifiPassword = doc["payload"]["password"];

      // Validate and truncate SSID to max 15 characters + null terminator
      size_t ssidLen = strlen(wifiSSID);
      if (ssidLen >= sizeof(wifiSSID) - 1) {
        ssidLen = sizeof(wifiSSID) - 2;  // Leave room for null terminator
      }
      strncpy((char*)wifiSSID, wifiSSID, ssidLen);
      ((char*)wifiSSID)[ssidLen] = '\0';

      // Validate and truncate password to max 15 characters + null terminator
      size_t passLen = strlen(wifiPassword);
      if (passLen >= sizeof(wifiPassword) - 1) {
        passLen = sizeof(wifiPassword) - 2;  // Leave room for null terminator
      }
      strncpy((char*)wifiPassword, wifiPassword, passLen);
      ((char*)wifiPassword)[passLen] = '\0';

      Serial.print("New WiFi SSID: ");
      Serial.println(wifiSSID);
      Serial.print("New WiFi Password: ");
      Serial.println(wifiPassword);

      // Reconnect to WiFi with new credentials
      wifiConnected = 0;
      
      // Disconnect current WiFi connection first
      WiFi.disconnect();
      delay(500);
      
      // Immediately notify clients we're reconnecting
      JsonDocument responseStatus;
      responseStatus["endpoint"] = "/status";
      responseStatus["value"] = "Connecting...";
      
      String output;
      serializeJson(responseStatus, output);
      ws.textAll(output);
      
      // Check WiFi STA connection, 
      wifiConnect();

      JsonDocument responseWifi;
      responseWifi["endpoint"] = "/wifi";
      responseWifi["value"] = "Settings updated, reconnecting...";
      
      String output2;
      serializeJson(responseWifi, output2);
      ws.textAll(output2);
    }

    // Route 4: Send current datetime to clients
    else if (strcmp(endpoint, "/datetime") == 0) {
      struct tm timeinfo;
      if (getLocalTime(&timeinfo)) {
        char timeStr[64];
        strftime(timeStr, sizeof(timeStr), "%A, %Y-%m-%d %H:%M:%S", &timeinfo);
        
        JsonDocument response;
        response["endpoint"] = "/datetime";
        response["value"] = timeStr;
        
        String output;
        serializeJson(response, output);
        ws.textAll(output);
      } else {
        // Fallback if time not synced
        JsonDocument response;
        response["endpoint"] = "/datetime";
        response["value"] = "Time not synced - connecting to NTP...";
        
        String output;
        serializeJson(response, output);
        ws.textAll(output);
      }
    }

    // Route 5: Handle time settings updates via WebSocket
    else if (strcmp(endpoint, "/time") == 0) {
      
      int year = doc["payload"]["year"];
      int month = doc["payload"]["month"];
      int day = doc["payload"]["day"];
      int hour = doc["payload"]["hour"];
      int minute = doc["payload"]["minute"];
      int gmtOffsetHours = doc["payload"]["gmtOffset"];

      // Validate date components
      if (year < 2000 || year > 2100) {
        doc["error"] = "Year must be between 2000 and 2100";
      } else if (month < 1 || month > 12) {
        doc["error"] = "Month must be between 1 and 12";
      } else if (day < 1 || day > 31) {
        doc["error"] = "Day must be between 1 and 31";
      } else if (hour < 0 || hour > 23) {
        doc["error"] = "Hour must be between 0 and 23";
      } else if (minute < 0 || minute > 59) {
        doc["error"] = "Minute must be between 0 and 59";
      } else {
        // Set the time using mktime with the new date components
        struct tm newTime;
        newTime.tm_year = year - 1900;
        newTime.tm_mon = month;
        newTime.tm_mday = day;
        newTime.tm_hour = hour;
        newTime.tm_min = minute;
        newTime.tm_sec = 0;
        newTime.tm_isdst = 0;
        
        // Set timezone (convert hours to seconds for configTime)
        configTime(gmtOffsetHours * 3600, 0, ntpServer[0]);
        
        char timeStr[64];
        strftime(timeStr, sizeof(timeStr), "%A, %Y-%m-%d %H:%M:%S", &newTime);
        
        doc["value"] = timeStr;
      }
      
      String output;
      serializeJson(doc, output);
      ws.textAll(output);
    }
  }
}

void onEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {

  if (type == WS_EVT_DATA) {

    handleWebSocketMessage(arg, data, len);
  }
}

// set system time from NTP with proper error handling and fallback
void getNTPtime() {

  struct tm timeinfo;

  // dont attempt this if we're not connected to wifi
  if (wifiConnected == 1) {

    for(int i = 0; i < 3; i++) {

      if (ntpConnected == 0) {

        // set system time from NTP servers (try first server, then others on failure)
        configTime(gmtOffset_hours * 3600, daylightSavings ? 3600 : 0, ntpServer[i]);

        if (getLocalTime(&timeinfo)) {
          Serial.print("NTP : ");
          Serial.print(ntpServer[i]);
          Serial.println(&timeinfo, " : %Y-%m-%d %H:%M:%S");

          ntpConnected = 1;
        }  
      }
    }
  }

  if (ntpConnected == 0) {
    Serial.println("NTP : System time not synced, no internet connection");
  }
}

// turn a sprinkler ON/OFF
void sprinklerSet(int i, int state) {

  sprinklerState[i] = state;

  // Invert logic: state=0 means ON (HIGH), state=1 means OFF (LOW)
  digitalWrite(sprinklerPin[i], state ? LOW : HIGH);

//  Serial.print("Sprinkler ");
//  Serial.print(i);
//  Serial.print(" ");
//  Serial.println(state);
}

// toggle sprinkler ON/OFF
void sprinklerToggle(int i) {

  if (sprinklerState[i] == 1) {

    sprinklerSet(i, 0);
  }

  else {

    sprinklerSet(i, 1);
  }
}

// generate webserver root page
String generateHTML() {

  String htmlContent = "<!DOCTYPE html> <html>\n";
  
  htmlContent += "<head><meta charset=\"utf-8\" name=\"viewport\" content=\"width=device-width\"\n";
  htmlContent += "<title>ESP32 Irrigation Controller</title>\n";
  htmlContent += "</head><body>\n";
  htmlContent += "<p>Hello world</p>\n";
  htmlContent += "</body>\n</html>\n";

  return(htmlContent);
}

// show local time

void printLocalTime() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    Serial.println("Failed to get time");
    return;
  }

  Serial.println(&timeinfo, "%A, %Y-%m-%d %H:%M:%S");
}

// read DHT sensor (temperature & humidity)

int readDHT() {

  float new_temperature;
  float new_humidity;

  // sensor disconnected, attempt to reconnect
  if (dhtConnected == 1) {

    // read DHT22 sensor, store result in globals
    new_humidity = dht.readHumidity();
    new_temperature = dht.readTemperature();

    if (isnan(new_humidity) || isnan(new_temperature)) {

      Serial.println("DHT22 : Failed to get temp/humidity");
      return(0);
    }

    // update globals with new readings
    temperature = new_temperature;
    humidity = new_humidity;

    Serial.print("DHT22 : Temp ");
    Serial.print(temperature);
    Serial.print("°C, Humidity ");
    Serial.print(humidity);
    Serial.println("%");

    return(1);
  }
};


// attempt to connect to wifi network with proper timeout and AP fallback
void wifiConnect() {

  // dont attempt to connect if we're already connected !
  if (wifiConnected == 0) {

    Serial.print("WIFI STATUS : Connecting to ");
    Serial.println(wifiSSID);

    WiFi.begin(wifiSSID, wifiPassword);

    // Track connection attempt start time for timeout
    unsigned long startTime = millis();
    const unsigned long WIFI_TIMEOUT_MS = 60000; // 60 seconds timeout

    while (millis() - startTime < WIFI_TIMEOUT_MS) {
      wl_status_t status = WiFi.status();
      
      if (status == WL_CONNECTED) {

        wifiConnected = 1;
        Serial.print("\nIP ADDR     : ");
        Serial.println(WiFi.localIP());

        // Notify websocket clients of connection
        JsonDocument responseConnected;
        responseConnected["endpoint"] = "/status";
        responseConnected["value"] = "Connected - IP: " + WiFi.localIP().toString();
        
        String output;
        serializeJson(responseConnected, output);
        ws.textAll(output);

        return; // Successfully connected, exit function
      }
      
      else {
        Serial.print(".");
        delay(500);
      }
    }

    // Failed to connect after timeout - switch to AP-only mode
    Serial.println("\nIP ADDR     : Failed to connect to WiFi, switching to AP-only mode");
    wifiConnected = 0;
    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP);
    WiFi.softAP(ap_ssid, ap_password);
    
    // Notify websocket clients of disconnection and AP mode
    JsonDocument responseDisconnected;
    responseDisconnected["endpoint"] = "/status";
    responseDisconnected["value"] = "Not connected to WiFi - AP Mode Active";
    
    String output2;
    serializeJson(responseDisconnected, output2);
    ws.textAll(output2);
  }
}

void setup() {

  // required to prevent serial monitor tool going bananas
  delay(2000);
  Serial.begin(115200);

  // set digital output pins, initial state is all OFF
  for(int i = 0; i < 8; i++) {
    pinMode(sprinklerPin[i], OUTPUT);
    sprinklerSet(i, sprinklerState[i]);
  }

  // Initialize DHT sensor
  dht.begin();
  Serial.println("DHT Sensor  : Initialized");

  // start wifi hotspot (AP) for fallback configuration
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(ap_ssid, ap_password);
  Serial.print("AP ADDR     : ");
  Serial.println(WiFi.softAPIP());

  // connect to wifi
  wifiConnect();

  ws.onEvent(onEvent);

  // attach websocket
  server.addHandler(&ws);

  // serve main html page (landing)
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", index_html);
  });

  // WiFi configuration page
  server.on("/wifi_config", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", wifi_config_html);
  });

  // WiFi status endpoint
  server.on("/status", HTTP_GET, [](AsyncWebServerRequest *request) {
    JsonDocument doc;
    doc["connected"] = wifiConnected;
    doc["ip"] = WiFi.localIP().toString();
    String output;
    serializeJson(doc, output);
    request->send(200, "application/json", output.c_str());
  });

  // DateTime endpoint
  server.on("/datetime", HTTP_GET, [](AsyncWebServerRequest *request) {
    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
      char timeStr[64];
      strftime(timeStr, sizeof(timeStr), "%A, %Y-%m-%d %H:%M:%S", &timeinfo);
      
      JsonDocument doc;
      doc["value"] = timeStr;
      String output;
      serializeJson(doc, output);
      request->send(200, "application/json", output.c_str());
    } else {
      JsonDocument doc;
      doc["value"] = "Time not synced - connecting to NTP...";
      String output;
      serializeJson(doc, output);
      request->send(200, "application/json", output.c_str());
    }
  });

  // Time configuration page
  server.on("/time_config", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", time_config_html);
  });

  // Time settings endpoint - set year, month, day, hour, minute, gmtOffset (in hours)
  server.on("/time", HTTP_POST, [](AsyncWebServerRequest *request) {
    JsonDocument doc;
    
    if (request->hasParam("year")) {
      int year = request->getParam("year")->value().toInt();
      
      int month = request->hasParam("month") ? request->getParam("month")->value().toInt() : 1;
      int day = request->hasParam("day") ? request->getParam("day")->value().toInt() : 1;
      int hour = request->hasParam("hour") ? request->getParam("hour")->value().toInt() : 0;
      int minute = request->hasParam("minute") ? request->getParam("minute")->value().toInt() : 0;
      int gmtOffsetHours = request->hasParam("gmtOffset") ? request->getParam("gmtOffset")->value().toInt() : -3;

      // Validate date components
      if (year < 2000 || year > 2100) {
        doc["error"] = "Year must be between 2000 and 2100";
      } else if (month < 1 || month > 12) {
        doc["error"] = "Month must be between 1 and 12";
      } else if (day < 1 || day > 31) {
        doc["error"] = "Day must be between 1 and 31";
      } else if (hour < 0 || hour > 23) {
        doc["error"] = "Hour must be between 0 and 23";
      } else if (minute < 0 || minute > 59) {
        doc["error"] = "Minute must be between 0 and 59";
      } else {
        // Set the time using mktime with the new date components
        struct tm newTime;
        newTime.tm_year = year - 1900;
        newTime.tm_mon = month;
        newTime.tm_mday = day;
        newTime.tm_hour = hour;
        newTime.tm_min = minute;
        newTime.tm_sec = 0;
        newTime.tm_isdst = 0;
        
        // Set timezone (convert hours to seconds for configTime)
        configTime(gmtOffsetHours * 3600, 0, ntpServer[0]);
        
        char timeStr[64];
        strftime(timeStr, sizeof(timeStr), "%A, %Y-%m-%d %H:%M:%S", &newTime);
        
        doc["value"] = timeStr;
      }
    } else {
      doc["error"] = "Missing required parameters";
    }
    
    String output;
    serializeJson(doc, output);
    request->send(200, "application/json", output.c_str());
  });

  // start webserver
  server.begin();
}

void loop() {

// TODO: read temp/humdity sensor every 10 minutes (implemented)
// TODO: update system time every hour (implemented with NTP fallback)
// TODO: set system time via web interface
// TODO: configure wifi & MQTT etc via web interface
// TODO: configure sprinkler start time, patterns & durations
// TODO: process sprinkler schedule events
// TODO: MQTT connection to homeassistant
// TODO: MQTT can DISABLE sprinklers (ie: tank empty, low power, it rained etc)
// TODO: humidity sensor should be able to detect when it rains, postpone sprinklers if that happens

// Note: If DHT sensor is NOT connected, ESP crashes into reboot loop ! Try 10k pullup resistor on data line

  // prevent memory leaks from disconnected clients (every 10 seconds)
  if (loopCounter % 10 == 0) {
    ws.cleanupClients();
  }

  // reconnect to wifi if its down, try once per minute
  if (loopCounter % 60 == 0) {

    Serial.print("Loop : ");
    Serial.print(loopCounter);
    Serial.println(" : Checking WiFi is up");

    wifiConnect();
  }

  // sync NTP time every 1 minute if connected to wifi but not synced
  if ((wifiConnected == 1) && (ntpConnected == 0) && (loopCounter % 600 == 0)) {
    getNTPtime();
  }

  // sync NTP time every hour if connected to wifi
  if ((wifiConnected == 1) && (loopCounter % 3600 == 0)) { 
    getNTPtime();
  }

  // check temperature and humidity every 10 minutes
  if ((dhtConnected == 1) && (loopCounter % 600 == 0)) {
    readDHT();    
  }


  // increment/reset loop counter (once per second)
  loopCounter++;

  // reset loop counter every hour
  if (loopCounter == 3600) {
    loopCounter = 0;
  }

  // Send datetime update via WebSocket every second
  struct tm timeinfo;
  if (getLocalTime(&timeinfo)) {
    char timeStr[64];
    strftime(timeStr, sizeof(timeStr), "%A, %Y-%m-%d %H:%M:%S", &timeinfo);
    
    JsonDocument response;
    response["endpoint"] = "/datetime";
    response["value"] = timeStr;
    
    String output;
    serializeJson(response, output);
    ws.textAll(output);
  }

  delay(1000);
}