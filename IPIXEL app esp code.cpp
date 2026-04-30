#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <Adafruit_NeoPixel.h>
#include <math.h>
#include <Ticker.h>

// ========== STABILITY IMPROVEMENTS ==========
Ticker wdtTicker;
void ICACHE_RAM_ATTR resetWatchdog() {
  ESP.wdtFeed();
}

// Memory optimization
#define WIFI_RECONNECT_INTERVAL 30000
unsigned long lastWiFiCheck = 0;
int wifiRetryCount = 0;

// Stack canary for stack overflow detection
uint32_t stackCanary;
#define STACK_CANARY 0xDEADBEEF

// Fast response - no delay for color updates
volatile bool colorUpdatePending = false;
volatile int pendingR = 0;
volatile int pendingG = 0;
volatile int pendingB = 0;

// RGB slider values
int redValue = 128;
int greenValue = 128;
int blueValue = 128;
int whiteDensityValue = 128;
int effectSpeedValue = 50;
int rainbowModeValue = 0;

// NEW: Running effect variables
int runningSpeedValue = 50;      // Running speed (0-100)
int colorChangeSpeedValue = 50;  // Color change speed (0-100)
int currentRunningEffect = 0;    // Current running effect (0-9)
bool isRunningEffectActive = false;

// Add missing sin8 function implementation
uint8_t sin8(uint8_t theta) {
  return (uint8_t)(sin(theta * TWO_PI / 255.0) * 127.5 + 127.5);
}

uint8_t cos8(uint8_t theta) {
  return (uint8_t)(cos(theta * TWO_PI / 255.0) * 127.5 + 127.5);
}

// Helper function for blending colors
uint8_t blend(uint8_t a, uint8_t b, float ratio) {
  return (uint8_t)(a * (1.0f - ratio) + b * ratio);
}

// WiFi Configuration
const char *ssid = "IPIXEL";
const char *password = "12345678";

// Advanced WiFi Settings
IPAddress apIP(192, 168, 4, 1);
IPAddress gateway(192, 168, 4, 1);
IPAddress subnet(255, 255, 255, 0);

// LED Configuration
const int LED_PIN = 4;      // D2 on NodeMCU (GPIO4)
const int NUM_LEDS = 16;    // 4x4 matrix = 16 LEDs
const int MAX_BRIGHTNESS = 255;

// Performance Settings
#define MAX_EFFECTS 121      // Updated to 121 to include 10 new running effects (111-120)

// Create server object
ESP8266WebServer webServer(80);

// Initialize NeoPixel strip
Adafruit_NeoPixel strip = Adafruit_NeoPixel(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

// ========== GLOBAL STATE VARIABLES ==========
bool isPoweredOn = true;
bool isEffectRunning = false;
int currentEffect = 0;
int currentBrightness = 128;
uint32_t currentColor = strip.Color(135, 206, 235);
unsigned long lastEffectUpdate = 0;
unsigned long lastClientRequest = 0;
unsigned long systemStartTime = 0;

// Effect variables
int effectCounter = 0;
int effectPosition = 0;
int hueCounter = 0;
int spiralCounter = 0;
int beatCounter = 0;
int meteorCounter = 0;
int waveCounter = 0;
int pulseCounter = 0;
int cometCounter = 0;

// NEW: Running effect specific variables
int runPosition = 0;
int runColorHue = 0;
int runPhase = 0;
float runAccumulator = 0;

// ========== STABILITY FUNCTIONS ==========
void checkStack() {
  if (stackCanary != STACK_CANARY) {
    Serial.println("CRITICAL: Stack overflow detected!");
    emergencyRestart();
  }
}

void feedWatchdog() {
  ESP.wdtFeed();
}

void emergencyRestart() {
  for (int i = 0; i < NUM_LEDS; i++) {
    strip.setPixelColor(i, 0);
  }
  strip.show();
  delay(100);
  ESP.restart();
}

void checkMemory() {
  static unsigned long lastMemoryCheck = 0;
  unsigned long currentTime = millis();
  
  if (currentTime - lastMemoryCheck > 60000) {
    lastMemoryCheck = currentTime;
    uint32_t freeHeap = ESP.getFreeHeap();
    
    if (freeHeap < 2048) {
      Serial.println("WARNING: Low memory!");
    }
  }
}

// INSTANT color update - no delay
void updateColorNow() {
  if (colorUpdatePending) {
    currentColor = strip.Color(pendingR, pendingG, pendingB);
    isEffectRunning = false;
    isRunningEffectActive = false;
    
    if (isPoweredOn) {
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, currentColor);
      }
      strip.setBrightness(currentBrightness);
      strip.show();
    }
    colorUpdatePending = false;
  }
}

// INSTANT brightness update
void updateBrightnessNow() {
  strip.setBrightness(currentBrightness);
  if (!isEffectRunning && !isRunningEffectActive && isPoweredOn) {
    strip.show();
  }
}

// ========== WEB SERVER HANDLERS ==========
void handleRoot() {
  lastClientRequest = millis();
  webServer.send(200, "text/plain", "LED_MATRIX_CONTROLLER_V2.0");
}

void handlePing() {
  lastClientRequest = millis();
  String response = "{\"status\":\"ok\",\"uptime\":" + String(millis() - systemStartTime) + 
                    ",\"effect\":" + String(currentEffect) + 
                    ",\"brightness\":" + String(currentBrightness) + 
                    ",\"power\":" + String(isPoweredOn ? "true" : "false") + "}";
  webServer.send(200, "application/json", response);
}

void handleHandshake() {
  lastClientRequest = millis();
  String response = "{\"device\":\"ESP8266_LED_Controller\",\"version\":\"2.0\",\"leds\":" + 
                    String(NUM_LEDS) + ",\"max_brightness\":" + String(MAX_BRIGHTNESS) + 
                    ",\"effects\":" + String(MAX_EFFECTS) + "}";
  webServer.send(200, "application/json", response);
}

// INSTANT color handler - no delay
void handleColor() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("hex")) {
    String hexStr = webServer.arg("hex");
    
    if (hexStr.length() == 6) {
      long hexColor = strtol(hexStr.c_str(), NULL, 16);
      
      pendingR = (hexColor >> 16) & 0xFF;
      pendingG = (hexColor >> 8) & 0xFF;
      pendingB = hexColor & 0xFF;
      colorUpdatePending = true;
      
      // INSTANT update - apply immediately
      updateColorNow();
      
      webServer.send(200, "application/json", "{\"status\":\"ok\"}");
    } else {
      webServer.send(400, "application/json", "{\"error\":\"Invalid hex\"}");
    }
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing hex\"}");
  }
}

// NEW: RGB Slider Handler
void handleRGB() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("r") && webServer.hasArg("g") && webServer.hasArg("b")) {
    redValue = webServer.arg("r").toInt();
    greenValue = webServer.arg("g").toInt();
    blueValue = webServer.arg("b").toInt();
    
    pendingR = redValue;
    pendingG = greenValue;
    pendingB = blueValue;
    colorUpdatePending = true;
    
    // INSTANT update
    updateColorNow();
    
    webServer.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing RGB values\"}");
  }
}

// NEW: RGBW Handler (for white density)
void handleRGBW() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("r") && webServer.hasArg("g") && webServer.hasArg("b") && webServer.hasArg("w")) {
    redValue = webServer.arg("r").toInt();
    greenValue = webServer.arg("g").toInt();
    blueValue = webServer.arg("b").toInt();
    whiteDensityValue = webServer.arg("w").toInt();
    
    // Mix RGB with white density
    float w = whiteDensityValue / 255.0;
    pendingR = constrain((int)(redValue * (1 - w) + 255 * w), 0, 255);
    pendingG = constrain((int)(greenValue * (1 - w) + 255 * w), 0, 255);
    pendingB = constrain((int)(blueValue * (1 - w) + 255 * w), 0, 255);
    colorUpdatePending = true;
    
    // INSTANT update
    updateColorNow();
    
    webServer.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing RGBW values\"}");
  }
}

// NEW: Effect Speed Handler
void handleSpeed() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("val")) {
    effectSpeedValue = webServer.arg("val").toInt();
    effectSpeedValue = constrain(effectSpeedValue, 0, 100);
    
    webServer.send(200, "application/json", "{\"status\":\"ok\",\"speed\":" + String(effectSpeedValue) + "}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing val\"}");
  }
}

// NEW: Rainbow Mode Handler - Activates effects 106-110
void handleRainbow() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("mode")) {
    rainbowModeValue = webServer.arg("mode").toInt();
    rainbowModeValue = constrain(rainbowModeValue, 0, 4);
    
    // Map mode to effect: 0=CLASS(106), 1=ROSE(107), 2=FAST(108), 3=WAVE(109), 4=PULSE(110)
    currentEffect = 106 + rainbowModeValue;
    isEffectRunning = true;
    isRunningEffectActive = false;
    
    // Reset effect counters
    effectCounter = 0;
    effectPosition = 0;
    hueCounter = 0;
    waveCounter = 0;
    pulseCounter = 0;
    
    webServer.send(200, "application/json", "{\"status\":\"ok\",\"mode\":" + String(rainbowModeValue) + ",\"effect\":" + String(currentEffect) + "}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing mode\"}");
  }
}

// ========== NEW RUNNING EFFECT HANDLERS ==========

// Handler for /running - Activates running effects 111-120
void handleRunning() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("effect") && webServer.hasArg("runSpeed") && webServer.hasArg("colorSpeed")) {
    int effect = webServer.arg("effect").toInt();
    runningSpeedValue = webServer.arg("runSpeed").toInt();
    colorChangeSpeedValue = webServer.arg("colorSpeed").toInt();
    
    runningSpeedValue = constrain(runningSpeedValue, 0, 100);
    colorChangeSpeedValue = constrain(colorChangeSpeedValue, 0, 100);
    effect = constrain(effect, 0, 9);
    
    currentRunningEffect = effect;
    currentEffect = 111 + effect;  // Map to effects 111-120
    isEffectRunning = false;
    isRunningEffectActive = true;
    
    // Reset running effect variables
    runPosition = 0;
    runColorHue = 0;
    runPhase = 0;
    runAccumulator = 0;
    effectCounter = 0;
    waveCounter = 0;
    
    webServer.send(200, "application/json", "{\"status\":\"ok\",\"runningEffect\":" + String(effect) + 
                    ",\"runSpeed\":" + String(runningSpeedValue) + 
                    ",\"colorSpeed\":" + String(colorChangeSpeedValue) + "}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing parameters\"}");
  }
}

// Handler for /runningSpeed - Updates running speed
void handleRunningSpeed() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("speed")) {
    runningSpeedValue = webServer.arg("speed").toInt();
    runningSpeedValue = constrain(runningSpeedValue, 0, 100);
    
    // Update current running effect if active
    if (webServer.hasArg("effect")) {
      currentRunningEffect = webServer.arg("effect").toInt();
    }
    if (webServer.hasArg("colorSpeed")) {
      colorChangeSpeedValue = webServer.arg("colorSpeed").toInt();
    }
    
    webServer.send(200, "application/json", "{\"status\":\"ok\",\"runningSpeed\":" + String(runningSpeedValue) + "}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing speed\"}");
  }
}

// Handler for /colorChangeSpeed - Updates color change speed
void handleColorChangeSpeed() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("speed")) {
    colorChangeSpeedValue = webServer.arg("speed").toInt();
    colorChangeSpeedValue = constrain(colorChangeSpeedValue, 0, 100);
    
    if (webServer.hasArg("effect")) {
      currentRunningEffect = webServer.arg("effect").toInt();
    }
    if (webServer.hasArg("runSpeed")) {
      runningSpeedValue = webServer.arg("runSpeed").toInt();
    }
    
    webServer.send(200, "application/json", "{\"status\":\"ok\",\"colorChangeSpeed\":" + String(colorChangeSpeedValue) + "}");
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing speed\"}");
  }
}

// INSTANT brightness handler - no delay, no restart
void handleBrightness() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("val")) {
    int val = webServer.arg("val").toInt();
    
    if (val >= 0 && val <= MAX_BRIGHTNESS) {
      currentBrightness = val;
      updateBrightnessNow();
      
      webServer.send(200, "application/json", "{\"status\":\"ok\",\"brightness\":" + String(val) + "}");
    } else {
      webServer.send(400, "application/json", "{\"error\":\"Invalid brightness\"}");
    }
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing val\"}");
  }
}

// FIXED Power toggle - proper ON/OFF, no blinking
void handleToggle() {
  lastClientRequest = millis();
  
  isPoweredOn = !isPoweredOn;
  
  if (!isPoweredOn) {
    // TURN OFF completely
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, 0);
    }
    isEffectRunning = false;
    isRunningEffectActive = false;
    strip.show();
  } else {
    // TURN ON with current color
    if (!isEffectRunning && !isRunningEffectActive) {
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, currentColor);
      }
      strip.setBrightness(currentBrightness);
      strip.show();
    } else {
      // Effect will resume in loop
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, currentColor);
      }
      strip.setBrightness(currentBrightness);
      strip.show();
    }
  }
  
  webServer.send(200, "application/json", "{\"status\":\"ok\",\"power\":\"" + String(isPoweredOn ? "ON" : "OFF") + "\"}");
}

void handleEffect() {
  lastClientRequest = millis();
  
  if (webServer.hasArg("id")) {
    int effectId = webServer.arg("id").toInt();
    
    if (effectId >= 0 && effectId < MAX_EFFECTS) {
      currentEffect = effectId;
      
      // Check if it's a running effect (111-120)
      if (effectId >= 111 && effectId <= 120) {
        isRunningEffectActive = true;
        isEffectRunning = false;
        currentRunningEffect = effectId - 111;
      } else {
        isEffectRunning = true;
        isRunningEffectActive = false;
      }
      
      // Reset all effect counters
      effectCounter = 0;
      effectPosition = 0;
      hueCounter = 0;
      spiralCounter = 0;
      beatCounter = 0;
      meteorCounter = 0;
      waveCounter = 0;
      pulseCounter = 0;
      cometCounter = 0;
      runPosition = 0;
      runColorHue = 0;
      runPhase = 0;
      runAccumulator = 0;
      
      webServer.send(200, "application/json", "{\"status\":\"ok\",\"effect\":" + String(effectId) + "}");
    } else {
      webServer.send(400, "application/json", "{\"error\":\"Invalid effect\"}");
    }
  } else {
    webServer.send(400, "application/json", "{\"error\":\"Missing id\"}");
  }
}

void handleStatus() {
  lastClientRequest = millis();
  
  String response = "{\"power\":" + String(isPoweredOn ? "true" : "false") + 
                    ",\"effect\":" + String(currentEffect) + 
                    ",\"effect_running\":" + String(isEffectRunning ? "true" : "false") + 
                    ",\"running_active\":" + String(isRunningEffectActive ? "true" : "false") +
                    ",\"brightness\":" + String(currentBrightness) + 
                    ",\"runningSpeed\":" + String(runningSpeedValue) +
                    ",\"colorChangeSpeed\":" + String(colorChangeSpeedValue) +
                    ",\"uptime\":" + String(millis() - systemStartTime) + "}";
  
  webServer.send(200, "application/json", response);
}

void handleReset() {
  lastClientRequest = millis();
  
  currentEffect = 0;
  currentBrightness = 128;
  currentColor = strip.Color(135, 206, 235);
  isEffectRunning = false;
  isRunningEffectActive = false;
  colorUpdatePending = false;
  redValue = 128;
  greenValue = 128;
  blueValue = 128;
  whiteDensityValue = 128;
  effectSpeedValue = 50;
  rainbowModeValue = 0;
  runningSpeedValue = 50;
  colorChangeSpeedValue = 50;
  
  for (int i = 0; i < NUM_LEDS; i++) {
    strip.setPixelColor(i, currentColor);
  }
  strip.setBrightness(currentBrightness);
  strip.show();
  
  webServer.send(200, "application/json", "{\"status\":\"ok\"}");
}

void handleNotFound() {
  webServer.send(404, "application/json", "{\"error\":\"Not Found\"}");
}

// ========== UTILITY FUNCTIONS ==========
uint32_t Wheel(byte WheelPos) {
  WheelPos = 255 - WheelPos;
  if(WheelPos < 85) {
    return strip.Color(255 - WheelPos * 3, 0, WheelPos * 3);
  }
  if(WheelPos < 170) {
    WheelPos -= 85;
    return strip.Color(0, WheelPos * 3, 255 - WheelPos * 3);
  }
  WheelPos -= 170;
  return strip.Color(WheelPos * 3, 255 - WheelPos * 3, 0);
}

// Get effect delay based on speed value
int getEffectDelay(int baseDelay) {
  // effectSpeedValue: 0 = fastest, 100 = slowest
  return map(effectSpeedValue, 0, 100, baseDelay / 2, baseDelay * 3);
}

// NEW: Get running effect delay based on running speed
int getRunningDelay(int baseDelay) {
  // runningSpeedValue: 0 = slowest, 100 = fastest
  return map(runningSpeedValue, 0, 100, baseDelay * 2, baseDelay / 3);
}

// NEW: Get color change delay based on color change speed
int getColorChangeDelay(int baseDelay) {
  // colorChangeSpeedValue: 0 = slowest, 100 = fastest
  return map(colorChangeSpeedValue, 0, 100, baseDelay * 3, baseDelay / 4);
}

// ========== ALL EFFECTS (0-110) ==========

// Effect 0: Solid Color
void effect0() {
  if (isPoweredOn) {
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, currentColor);
    }
    strip.show();
  }
}

// Effect 1: Rainbow
void effect1() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, Wheel((i + effectCounter) & 255));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 2: Rainbow Cycle
void effect2() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, Wheel(((i * 256 / NUM_LEDS) + effectCounter) & 255));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256 * 5) effectCounter = 0;
  }
}

// Effect 3: Color Wipe
void effect3() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    strip.setPixelColor(effectPosition, currentColor);
    strip.show();
    effectPosition++;
    if (effectPosition >= NUM_LEDS) {
      effectPosition = 0;
      for (int j = 0; j < NUM_LEDS; j++) {
        strip.setPixelColor(j, 0);
      }
    }
  }
}

// Effect 4: Theater Chase
void effect4() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if ((i + effectPosition) % 3 == 0) {
        strip.setPixelColor(i, currentColor);
      } else {
        strip.setPixelColor(i, 0);
      }
    }
    strip.show();
    effectPosition++;
    if (effectPosition >= 3) effectPosition = 0;
  }
}

// Effect 5: Blink
void effect5() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(500);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    if (effectCounter % 2 == 0) {
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, currentColor);
      }
    } else {
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, 0);
      }
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 6: Running Lights
void effect6() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int brightness = sin8((i * 256 / NUM_LEDS) + effectCounter) / 2;
      strip.setPixelColor(i, strip.Color(
        (currentColor >> 16 & 0xFF) * brightness / 255,
        (currentColor >> 8 & 0xFF) * brightness / 255,
        (currentColor & 0xFF) * brightness / 255
      ));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 7: Meteor
void effect7() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(
        (currentColor >> 16 & 0xFF) * 0.7,
        (currentColor >> 8 & 0xFF) * 0.7,
        (currentColor & 0xFF) * 0.7
      ));
    }
    for (int i = 0; i < 5; i++) {
      int pos = (meteorCounter - i + NUM_LEDS) % NUM_LEDS;
      int brightness = 255 - (i * 50);
      if (brightness > 0) {
        strip.setPixelColor(pos, strip.Color(
          (currentColor >> 16 & 0xFF) * brightness / 255,
          (currentColor >> 8 & 0xFF) * brightness / 255,
          (currentColor & 0xFF) * brightness / 255
        ));
      }
    }
    strip.show();
    meteorCounter++;
    if (meteorCounter >= NUM_LEDS) meteorCounter = 0;
  }
}

// Effect 8: Twinkle
void effect8() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    if (random(10) == 0) {
      int led = random(NUM_LEDS);
      strip.setPixelColor(led, currentColor);
    } else {
      for (int i = 0; i < NUM_LEDS; i++) {
        uint32_t color = strip.getPixelColor(i);
        int r = (color >> 16) & 0xFF;
        int g = (color >> 8) & 0xFF;
        int b = color & 0xFF;
        r = r * 0.9;
        g = g * 0.9;
        b = b * 0.9;
        strip.setPixelColor(i, strip.Color(r, g, b));
      }
    }
    strip.show();
  }
}

// Effect 9: Cycling Wipe
void effect9() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if (i == effectPosition) {
        strip.setPixelColor(i, currentColor);
      } else {
        strip.setPixelColor(i, Wheel((i * 256 / NUM_LEDS) & 255));
      }
    }
    strip.show();
    effectPosition++;
    if (effectPosition >= NUM_LEDS) effectPosition = 0;
  }
}

// Effect 10: Fire
void effect10() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int flicker = random(150, 255);
      strip.setPixelColor(i, strip.Color(flicker, (int)(flicker * 0.4), (int)(flicker * 0.1)));
    }
    strip.show();
  }
}

// Effect 11: Confetti
void effect11() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (color >> 16) & 0xFF;
      int g = (color >> 8) & 0xFF;
      int b = color & 0xFF;
      strip.setPixelColor(i, strip.Color((int)(r * 0.8), (int)(g * 0.8), (int)(b * 0.8)));
    }
    if (random(5) == 0) {
      strip.setPixelColor(random(NUM_LEDS), Wheel(random(256)));
    }
    strip.show();
  }
}

// Effect 12: Police
void effect12() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    if (effectCounter % 4 < 2) {
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, (i % 2 == 0) ? strip.Color(255, 0, 0) : 0);
      }
    } else {
      for (int i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, (i % 2 == 1) ? strip.Color(0, 0, 255) : 0);
      }
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 13: BPM
void effect13() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(60);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int beat = sin8(beatCounter);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, Wheel(beat + (i * 256 / NUM_LEDS)));
    }
    strip.show();
    beatCounter++;
    if (beatCounter >= 256) beatCounter = 0;
  }
}

// Effect 14: Strobe
void effect14() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    if (effectCounter % 2 == 0) {
      for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, strip.Color(255, 255, 255));
    } else {
      for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 15: Waves
void effect15() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 16) + waveCounter);
      strip.setPixelColor(i, strip.Color(wave, wave/2, 255-wave));
    }
    strip.show();
    waveCounter++;
    if (waveCounter >= 256) waveCounter = 0;
  }
}

// Effect 16: Comet
void effect16() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(40);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    for (int i = 0; i < 4; i++) {
      int pos = (cometCounter - i + NUM_LEDS) % NUM_LEDS;
      int brightness = 255 - (i * 60);
      if (brightness > 0) {
        strip.setPixelColor(pos, Wheel((effectCounter + i * 20) % 256));
      }
    }
    strip.show();
    cometCounter++;
    effectCounter += 5;
    if (cometCounter >= NUM_LEDS) cometCounter = 0;
  }
}

// Effect 17: Checkerboard
void effect17() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(500);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if (((i / 4) + (i % 4) + effectCounter) % 2 == 0) {
        strip.setPixelColor(i, currentColor);
      } else {
        strip.setPixelColor(i, 0);
      }
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 18: Split Color
void effect18() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if (i < NUM_LEDS/2) {
        strip.setPixelColor(i, currentColor);
      } else {
        strip.setPixelColor(i, Wheel(effectCounter % 256));
      }
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 19: Rainbow Fast
void effect19() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(10);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, Wheel((i + effectCounter) & 255));
    }
    strip.show();
    effectCounter += 3;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 20: Reverse Wipe
void effect20() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    strip.setPixelColor(NUM_LEDS - 1 - effectPosition, currentColor);
    strip.show();
    effectPosition++;
    if (effectPosition >= NUM_LEDS) {
      effectPosition = 0;
      for (int j = 0; j < NUM_LEDS; j++) strip.setPixelColor(j, 0);
    }
  }
}

// Effect 21: Theater Rainbow
void effect21() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if ((i + effectPosition) % 3 == 0) {
        strip.setPixelColor(i, Wheel((i * 256 / NUM_LEDS) & 255));
      } else {
        strip.setPixelColor(i, 0);
      }
    }
    strip.show();
    effectPosition++;
    if (effectPosition >= 3) effectPosition = 0;
  }
}

// Effect 22: Twinkle Random
void effect22() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(80);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (color >> 16) & 0xFF;
      int g = (color >> 8) & 0xFF;
      int b = color & 0xFF;
      strip.setPixelColor(i, strip.Color((int)(r * 0.85), (int)(g * 0.85), (int)(b * 0.85)));
    }
    if (random(3) == 0) {
      strip.setPixelColor(random(NUM_LEDS), Wheel(random(256)));
    }
    strip.show();
  }
}

// Effect 23: Pulse
void effect23() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int pulse = sin8(pulseCounter);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(
        (int)(((currentColor >> 16) & 0xFF) * pulse / 255.0f),
        (int)(((currentColor >> 8) & 0xFF) * pulse / 255.0f),
        (int)((currentColor & 0xFF) * pulse / 255.0f)
      ));
    }
    strip.show();
    pulseCounter++;
    if (pulseCounter >= 256) pulseCounter = 0;
  }
}

// Effect 24: Sparkle
void effect24() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, strip.Color(10, 10, 10));
    for (int i = 0; i < 3; i++) strip.setPixelColor(random(NUM_LEDS), strip.Color(255, 255, 255));
    strip.show();
  }
}

// Effect 25: Bounce
void effect25() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    int pos = abs((effectPosition % (NUM_LEDS * 2 - 2)) - (NUM_LEDS - 1));
    strip.setPixelColor(pos, currentColor);
    strip.show();
    effectPosition++;
    if (effectPosition >= NUM_LEDS * 2 - 2) effectPosition = 0;
  }
}

// Effect 26: Fade In Out
void effect26() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int brightness = sin8(effectCounter);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(
        (int)(((currentColor >> 16) & 0xFF) * brightness / 255.0f),
        (int)(((currentColor >> 8) & 0xFF) * brightness / 255.0f),
        (int)((currentColor & 0xFF) * brightness / 255.0f)
      ));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 27: Dual Chase
void effect27() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(80);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if ((i + effectPosition) % 4 == 0) {
        strip.setPixelColor(i, currentColor);
      } else if ((i + effectPosition) % 4 == 2) {
        strip.setPixelColor(i, Wheel(effectCounter % 256));
      } else {
        strip.setPixelColor(i, 0);
      }
    }
    strip.show();
    effectPosition++;
    effectCounter += 10;
    if (effectPosition >= 4) effectPosition = 0;
  }
}

// Effect 28: Rainbow Wave
void effect28() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 32) + effectCounter);
      strip.setPixelColor(i, Wheel(wave));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 29: Meteor Rainbow
void effect29() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (color >> 16) & 0xFF;
      int g = (color >> 8) & 0xFF;
      int b = color & 0xFF;
      strip.setPixelColor(i, strip.Color((int)(r * 0.8), (int)(g * 0.8), (int)(b * 0.8)));
    }
    for (int i = 0; i < 5; i++) {
      int pos = (effectPosition - i + NUM_LEDS) % NUM_LEDS;
      int brightness = 255 - (i * 50);
      if (brightness > 0) {
        strip.setPixelColor(pos, Wheel((effectCounter + i * 30) % 256));
      }
    }
    strip.show();
    effectPosition++;
    effectCounter += 5;
    if (effectPosition >= NUM_LEDS) effectPosition = 0;
  }
}

// ========== NEW HIGH-QUALITY EFFECTS 30-59 ==========

void effect30() {
  static uint16_t hue = 0;
  static uint8_t breath = 0;
  static int8_t breathDir = 1;
  static float wavePos = 0;
  
  hue += 256;
  breath += breathDir * 2;
  if(breath >= 255 || breath <= 64) breathDir *= -1;
  wavePos += 0.3;
  if(wavePos >= TWO_PI) wavePos = 0;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float wave1 = sin(i * 0.2 + wavePos) * 0.5 + 0.5;
    float wave2 = cos(i * 0.15 - wavePos * 1.5) * 0.5 + 0.5;
    float wave3 = sin(i * 0.25 + wavePos * 2) * 0.5 + 0.5;
    
    uint8_t r = (uint8_t)(breath * wave1);
    uint8_t g = (uint8_t)(breath * wave2);
    uint8_t b = (uint8_t)(breath * wave3);
    
    uint32_t color = strip.ColorHSV(hue + i * 256, 255, 255);
    r = (uint8_t)(((color >> 16) & 0xFF) * wave1);
    g = (uint8_t)(((color >> 8) & 0xFF) * wave2);
    b = (uint8_t)((color & 0xFF) * wave3);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect31() {
  static uint16_t hue1 = 0, hue2 = 32768, hue3 = 16384;
  static float pos1 = 0, pos2 = 30, pos3 = 15;
  static float dir1 = 1, dir2 = -0.8, dir3 = 1.2;
  
  hue1 += 128; hue2 += 96; hue3 += 160;
  pos1 += dir1; pos2 += dir2; pos3 += dir3;
  if(pos1 >= NUM_LEDS || pos1 <= 0) dir1 *= -1;
  if(pos2 >= NUM_LEDS || pos2 <= 0) dir2 *= -1;
  if(pos3 >= NUM_LEDS || pos3 <= 0) dir3 *= -1;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float d1 = abs(i - pos1) / 10.0;
    float d2 = abs(i - pos2) / 8.0;
    float d3 = abs(i - pos3) / 12.0;
    
    uint8_t b1 = (d1 < 1) ? (uint8_t)(255 * (1 - d1)) : 0;
    uint8_t b2 = (d2 < 1) ? (uint8_t)(255 * (1 - d2)) : 0;
    uint8_t b3 = (d3 < 1) ? (uint8_t)(255 * (1 - d3)) : 0;
    
    uint32_t c1 = strip.ColorHSV(hue1, 255, b1);
    uint32_t c2 = strip.ColorHSV(hue2, 255, b2);
    uint32_t c3 = strip.ColorHSV(hue3, 255, b3);
    
    uint8_t r = (uint8_t)min(255, (int)((c1>>16)&0xFF) + (int)((c2>>16)&0xFF) + (int)((c3>>16)&0xFF));
    uint8_t g = (uint8_t)min(255, (int)((c1>>8)&0xFF) + (int)((c2>>8)&0xFF) + (int)((c3>>8)&0xFF));
    uint8_t b = (uint8_t)min(255, (int)(c1&0xFF) + (int)(c2&0xFF) + (int)(c3&0xFF));
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect32() {
  static uint16_t phase = 0;
  phase += 64;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float plasma1 = sin(i * 0.1 + phase * 0.01) * 128 + 128;
    float plasma2 = cos(i * 0.15 - phase * 0.008) * 128 + 128;
    float plasma3 = sin(i * 0.08 + phase * 0.012) * 128 + 128;
    float plasma4 = cos(i * 0.2 + phase * 0.005) * 128 + 128;
    
    uint8_t r = (uint8_t)((plasma1 + plasma3) / 2);
    uint8_t g = (uint8_t)((plasma2 + plasma4) / 2);
    uint8_t b = (uint8_t)((plasma1 + plasma2 + plasma3 + plasma4) / 4);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect33() {
  static uint8_t meteorPos[8] = {0,7,15,22,30,37,45,52};
  static uint8_t meteorLen[8] = {5,3,7,4,6,3,5,4};
  static uint16_t meteorHue[8] = {0,8192,16384,24576,32768,40960,49152,57344};
  
  for(int m = 0; m < 8; m++) {
    meteorPos[m]++;
    meteorHue[m] += 512;
    if(meteorPos[m] >= NUM_LEDS + meteorLen[m]) {
      meteorPos[m] = 0;
      meteorLen[m] = random(3, 8);
    }
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    int r = 0, g = 0, b = 0;
    
    for(int m = 0; m < 8; m++) {
      if(i <= meteorPos[m] && i >= meteorPos[m] - meteorLen[m]) {
        uint8_t bright = (uint8_t)(255 * (1 - (meteorPos[m] - i) / (float)meteorLen[m]));
        uint32_t color = strip.ColorHSV(meteorHue[m], 255, bright);
        r += (color >> 16) & 0xFF;
        g += (color >> 8) & 0xFF;
        b += color & 0xFF;
      }
    }
    
    strip.setPixelColor(i, strip.Color(min(255, r), min(255, g), min(255, b)));
  }
  strip.show();
}

void effect34() {
  static uint16_t hue = 0;
  static float time = 0;
  hue += 128;
  time += 0.05;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float angle = i * 0.2 + time;
    float spiral1 = sin(angle) * cos(time * 0.5);
    float spiral2 = cos(angle * 1.3) * sin(time * 0.7);
    float spiral3 = sin(angle * 0.7 + time) * cos(time * 0.3);
    
    uint8_t r = (uint8_t)(128 + 127 * spiral1);
    uint8_t g = (uint8_t)(128 + 127 * spiral2);
    uint8_t b = (uint8_t)(128 + 127 * spiral3);
    
    uint32_t color = strip.ColorHSV(hue + i * 512, 255, 255);
    r = (uint8_t)((r * ((color >> 16) & 0xFF)) >> 8);
    g = (uint8_t)((g * ((color >> 8) & 0xFF)) >> 8);
    b = (uint8_t)((b * (color & 0xFF)) >> 8);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect35() {
  static float fireHeat[60] = {0};
  static uint8_t cooling = 55;
  static uint8_t sparking = 120;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    fireHeat[i] = fireHeat[i] * 0.8;
  }
  
  for(int i = 0; i < 5; i++) {
    int pos = random(NUM_LEDS);
    fireHeat[pos] += random(160, 255);
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    if(i < NUM_LEDS - 1) {
      fireHeat[i] = (fireHeat[i] + fireHeat[i+1] * 0.3) / 1.3;
    }
    if(i > 0) {
      fireHeat[i] = (fireHeat[i] + fireHeat[i-1] * 0.2) / 1.2;
    }
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    uint8_t heat = (uint8_t)constrain((int)fireHeat[i], 0, 255);
    uint8_t r = heat;
    uint8_t g = (uint8_t)(heat * 0.4);
    uint8_t b = (uint8_t)(heat * 0.1);
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
  delay(20);
}

void effect36() {
  static uint16_t hue = 0;
  static uint8_t pos = 0;
  static bool dir = true;
  
  hue += 512;
  dir ? pos++ : pos--;
  if(pos >= NUM_LEDS - 1) dir = false;
  if(pos == 0) dir = true;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    int dist = abs(i - pos);
    float brightness = exp(-dist * 0.3) * 255;
    
    uint32_t color = strip.ColorHSV(hue, 255, (uint8_t)brightness);
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect37() {
  static float time = 0;
  static uint16_t baseHue = 0;
  time += 0.03;
  baseHue += 64;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float noise1 = sin(i * 0.3 + time) * cos(i * 0.15 - time * 0.5);
    float noise2 = cos(i * 0.2 + time * 0.8) * sin(i * 0.25 - time);
    float noise3 = sin(i * 0.1 - time * 1.2) * cos(i * 0.35 + time * 0.6);
    
    uint8_t r = (uint8_t)(128 + 127 * noise1);
    uint8_t g = (uint8_t)(128 + 127 * noise2);
    uint8_t b = (uint8_t)(128 + 127 * noise3);
    
    uint16_t hueShift = baseHue + i * 256 + (uint16_t)(time * 1000);
    uint32_t color = strip.ColorHSV(hueShift, 255, 255);
    
    r = (uint8_t)((r * ((color >> 16) & 0xFF)) >> 8);
    g = (uint8_t)((g * ((color >> 8) & 0xFF)) >> 8);
    b = (uint8_t)((b * (color & 0xFF)) >> 8);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect38() {
  static float pendulum = 0;
  static float velocity = 0.2;
  static float gravity = 0.01;
  static uint16_t hue = 0;
  
  velocity += gravity * sin(pendulum);
  pendulum += velocity;
  hue += 256;
  
  float center = NUM_LEDS / 2;
  float amplitude = NUM_LEDS / 3;
  float pos = center + amplitude * sin(pendulum);
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float dist = abs(i - pos);
    float brightness = (dist < 15) ? 255 * (1 - dist/15) * (1 - dist/15) : 0;
    
    uint32_t color = strip.ColorHSV(hue + i * 128, 255, (uint8_t)brightness);
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect39() {
  static uint8_t matrix[60] = {0};
  static uint16_t hue = 0;
  
  hue += 128;
  
  for(int i = NUM_LEDS-1; i > 0; i--) {
    matrix[i] = matrix[i-1];
  }
  
  if(random(100) < 40) {
    matrix[0] = random(100, 255);
  } else {
    matrix[0] = max(0, matrix[0] - 30);
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    if(matrix[i] > 0) {
      uint8_t bright = matrix[i];
      uint32_t color = strip.ColorHSV(hue, 255, bright);
      strip.setPixelColor(i, color);
      matrix[i] = max(0, matrix[i] - 5);
    } else {
      strip.setPixelColor(i, strip.Color(0, 0, 0));
    }
  }
  strip.show();
}

void effect40() {
  static uint16_t hue = 0;
  static float angle = 0;
  hue += 192;
  angle += 0.05;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float rad = i * 0.3 + angle;
    float pattern1 = sin(rad) * 0.5 + 0.5;
    float pattern2 = cos(rad * 1.5) * 0.5 + 0.5;
    float pattern3 = sin(rad * 2.3 + angle) * 0.5 + 0.5;
    
    uint8_t r = (uint8_t)(255 * pattern1);
    uint8_t g = (uint8_t)(255 * pattern2);
    uint8_t b = (uint8_t)(255 * pattern3);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect41() {
  static uint16_t hue1 = 0, hue2 = 21845, hue3 = 43690;
  static float offset1 = 0, offset2 = 2, offset3 = 4;
  
  hue1 += 85; hue2 += 113; hue3 += 141;
  offset1 += 0.2; offset2 += 0.3; offset3 += 0.15;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float v1 = sin(i * 0.3 + offset1) * 0.5 + 0.5;
    float v2 = cos(i * 0.25 + offset2) * 0.5 + 0.5;
    float v3 = sin(i * 0.2 + offset3) * 0.5 + 0.5;
    
    uint32_t c1 = strip.ColorHSV(hue1, 255, (uint8_t)(255 * v1));
    uint32_t c2 = strip.ColorHSV(hue2, 255, (uint8_t)(255 * v2));
    uint32_t c3 = strip.ColorHSV(hue3, 255, (uint8_t)(255 * v3));
    
    uint8_t r = (uint8_t)((((c1>>16)&0xFF) + ((c2>>16)&0xFF) + ((c3>>16)&0xFF)) / 3);
    uint8_t g = (uint8_t)((((c1>>8)&0xFF) + ((c2>>8)&0xFF) + ((c3>>8)&0xFF)) / 3);
    uint8_t b = (uint8_t)(((c1&0xFF) + (c2&0xFF) + (c3&0xFF)) / 3);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect42() {
  static uint16_t hue = 0;
  static float bouncePos[5] = {10, 20, 30, 40, 50};
  static float bounceVel[5] = {2.1, -1.8, 1.5, -2.3, 1.9};
  static float gravity = 0.3;
  
  hue += 256;
  
  for(int b = 0; b < 5; b++) {
    bounceVel[b] += gravity;
    bouncePos[b] += bounceVel[b];
    
    if(bouncePos[b] >= NUM_LEDS - 1) {
      bouncePos[b] = NUM_LEDS - 1;
      bounceVel[b] *= -0.7;
    }
    if(bouncePos[b] <= 0) {
      bouncePos[b] = 0;
      bounceVel[b] *= -0.7;
    }
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    int r = 0, g = 0, b = 0;
    
    for(int ball = 0; ball < 5; ball++) {
      float dist = abs(i - bouncePos[ball]);
      if(dist < 8) {
        uint8_t bright = (uint8_t)(200 * (1 - dist/8));
        uint32_t color = strip.ColorHSV(hue + ball * 13107, 255, bright);
        r += (color >> 16) & 0xFF;
        g += (color >> 8) & 0xFF;
        b += color & 0xFF;
      }
    }
    
    strip.setPixelColor(i, strip.Color(min(255, r), min(255, g), min(255, b)));
  }
  strip.show();
  delay(10);
}

void effect43() {
  static float time = 0;
  time += 0.04;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float heartBeat = sin(time * 3) * 0.3;
    heartBeat = heartBeat * heartBeat * heartBeat;
    
    float baseVal = 0.3 + heartBeat * 0.7;
    float r = baseVal * (sin(i * 0.2 + time) * 0.5 + 0.5);
    float g = baseVal * (cos(i * 0.15 + time * 0.7) * 0.5 + 0.5);
    float b = baseVal * (sin(i * 0.25 - time * 0.5) * 0.5 + 0.5);
    
    strip.setPixelColor(i, strip.Color((uint8_t)(r*255), (uint8_t)(g*255), (uint8_t)(b*255)));
  }
  strip.show();
}

void effect44() {
  static uint16_t hue = 0;
  static uint8_t segments[6] = {0};
  static int8_t segDir[6] = {1, -1, 1, -1, 1, -1};
  
  hue += 300;
  
  for(int s = 0; s < 6; s++) {
    segments[s] += segDir[s];
    if(segments[s] >= 10 || segments[s] == 0) segDir[s] *= -1;
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    int seg = i / 10;
    uint8_t bright = segments[seg] * 25;
    uint32_t color = strip.ColorHSV(hue + seg * 10922, 255, bright);
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect45() {
  static uint16_t hue = 0;
  static float time = 0;
  hue += 64;
  time += 0.02;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float kaleido1 = sin(i * 0.5 + time) * cos(i * 0.3 - time * 0.5);
    float kaleido2 = cos(i * 0.4 + time * 0.7) * sin(i * 0.6 - time * 0.3);
    float kaleido3 = sin(i * 0.2 - time) * cos(i * 0.8 + time * 0.4);
    
    uint8_t r = (uint8_t)(128 + 127 * kaleido1);
    uint8_t g = (uint8_t)(128 + 127 * kaleido2);
    uint8_t b = (uint8_t)(128 + 127 * kaleido3);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect46() {
  static uint16_t hue = 0;
  static float waveAngle = 0;
  hue += 85;
  waveAngle += 0.1;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float wave = sin(i * 0.4 + waveAngle) * 0.5 + 0.5;
    wave = wave * wave * wave;
    
    uint8_t bright = (uint8_t)(wave * 255);
    uint32_t color = strip.ColorHSV(hue + i * 128, 255, bright);
    
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect47() {
  static float particles[15][3];
  static bool init = false;
  
  if(!init) {
    for(int p = 0; p < 15; p++) {
      particles[p][0] = random(NUM_LEDS);
      particles[p][1] = random(50, 200) / 100.0;
      particles[p][2] = random(65535);
    }
    init = true;
  }
  
  for(int p = 0; p < 15; p++) {
    particles[p][0] += particles[p][1];
    particles[p][2] += 256;
    
    if(particles[p][0] >= NUM_LEDS) {
      particles[p][0] = 0;
      particles[p][1] = random(50, 200) / 100.0;
    }
    if(particles[p][0] < 0) {
      particles[p][0] = NUM_LEDS - 1;
      particles[p][1] = -random(50, 200) / 100.0;
    }
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    int r = 0, g = 0, b = 0;
    
    for(int p = 0; p < 15; p++) {
      float dist = abs(i - particles[p][0]);
      if(dist < 5) {
        uint8_t bright = (uint8_t)(200 * (1 - dist/5));
        uint32_t color = strip.ColorHSV((uint16_t)particles[p][2], 255, bright);
        r += (color >> 16) & 0xFF;
        g += (color >> 8) & 0xFF;
        b += color & 0xFF;
      }
    }
    
    strip.setPixelColor(i, strip.Color(min(255, r), min(255, g), min(255, b)));
  }
  strip.show();
}

void effect48() {
  static uint16_t hue = 0;
  static float morph = 0;
  hue += 128;
  morph += 0.03;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float patternA = sin(i * 0.3) * 0.5 + 0.5;
    float patternB = cos(i * 0.25) * 0.5 + 0.5;
    float patternC = sin(i * 0.2) * cos(i * 0.15);
    
    float blend = (sin(morph) + 1) * 0.5;
    float finalPattern = patternA * (1 - blend) + patternB * blend;
    finalPattern = finalPattern * 0.7 + patternC * 0.3;
    
    uint8_t bright = (uint8_t)(finalPattern * 255);
    uint32_t color = strip.ColorHSV(hue + i * 256, 255, bright);
    
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect49() {
  static uint16_t hue = 0;
  static float rotation = 0;
  hue += 200;
  rotation += 0.08;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float angle = i * 0.5 + rotation;
    
    float r = sin(angle) * 0.5 + 0.5;
    float g = sin(angle + 2.094) * 0.5 + 0.5;
    float b = sin(angle + 4.188) * 0.5 + 0.5;
    
    r = r * r;
    g = g * g;
    b = b * b;
    
    strip.setPixelColor(i, strip.Color((uint8_t)(r*255), (uint8_t)(g*255), (uint8_t)(b*255)));
  }
  strip.show();
}

void effect50() {
  static uint8_t audioSim[60] = {0};
  static uint16_t hue = 0;
  
  hue += 150;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    audioSim[i] = (uint8_t)(audioSim[i] * 0.7);
  }
  
  for(int b = 0; b < 7; b++) {
    int band = b * 8;
    float simVal = sin(millis() * 0.005 * (b+1)) * 0.5 + 0.5;
    simVal = simVal * simVal;
    
    for(int i = 0; i < 8 && band + i < NUM_LEDS; i++) {
      audioSim[band + i] = max(audioSim[band + i], (uint8_t)(simVal * 255));
    }
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    uint32_t color = strip.ColorHSV(hue + i * 100, 255, audioSim[i]);
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect51() {
  static float time = 0;
  static uint16_t hue = 0;
  time += 0.05;
  hue += 111;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float fractal1 = sin(i * 0.1 + time);
    float fractal2 = sin(i * 0.3 - time * 0.7) * 0.5;
    float fractal3 = sin(i * 0.7 + time * 0.3) * 0.25;
    
    float fractal = (fractal1 + fractal2 + fractal3) / 1.75;
    fractal = fractal * 0.5 + 0.5;
    
    uint8_t r = (uint8_t)(fractal * 255);
    uint8_t g = (uint8_t)(fractal * 200);
    uint8_t b = (uint8_t)(fractal * 255);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect52() {
  static uint16_t hue = 0;
  static float vortex = 0;
  hue += 180;
  vortex += 0.06;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float center = NUM_LEDS / 2.0;
    float distFromCenter = (i - center) / center;
    
    float spiral = distFromCenter * 10 + vortex;
    
    float r = sin(spiral) * 0.5 + 0.5;
    float g = cos(spiral * 0.8) * 0.5 + 0.5;
    float b = sin(spiral * 1.2 + 1) * 0.5 + 0.5;
    
    float distanceFade = 1 - abs(distFromCenter) * 0.5;
    r *= distanceFade;
    g *= distanceFade;
    b *= distanceFade;
    
    strip.setPixelColor(i, strip.Color((uint8_t)(r*255), (uint8_t)(g*255), (uint8_t)(b*255)));
  }
  strip.show();
}

void effect53() {
  static uint16_t hue = 0;
  static float time = 0;
  hue += 95;
  time += 0.02;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float starlight = 0;
    
    for(int s = 0; s < 5; s++) {
      float starPos = (s * 12 + time * 20);
      starPos = fmod(starPos, NUM_LEDS);
      
      float dist = abs(i - starPos);
      if(dist < 8) {
        starlight += (1 - dist/8) * (sin(time * 5 + s) * 0.3 + 0.7);
      }
    }
    
    starlight = min(1.0f, starlight);
    uint8_t bright = (uint8_t)(starlight * 255);
    
    uint32_t color = strip.ColorHSV(hue + i * 50, 255, bright);
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect54() {
  static uint16_t hue = 0;
  static float phase = 0;
  hue += 200;
  phase += 0.07;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float triangle = fmod(i * 0.2 + phase, 2.0);
    if(triangle > 1) triangle = 2 - triangle;
    
    float saw = fmod(i * 0.15 - phase, 1.0);
    
    float square = sin(i * 0.3 + phase) > 0 ? 1 : 0;
    
    float mixed = (triangle * 0.5 + saw * 0.3 + square * 0.2);
    
    uint8_t r = (uint8_t)(mixed * 255);
    uint8_t g = (uint8_t)((1 - mixed) * 200);
    uint8_t b = (uint8_t)((triangle * saw) * 255);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect55() {
  static uint16_t hue = 0;
  static float expand = 0;
  static bool expanding = true;
  
  hue += 150;
  
  if(expanding) {
    expand += 0.05;
    if(expand >= 3.14) expanding = false;
  } else {
    expand -= 0.05;
    if(expand <= 0) expanding = true;
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float center = NUM_LEDS / 2.0;
    float dist = abs(i - center) / center;
    
    float breath = sin(dist * 3.14 * 2 + expand) * 0.5 + 0.5;
    breath = breath * breath;
    
    uint8_t bright = (uint8_t)(breath * 255);
    uint32_t color = strip.ColorHSV(hue + i * 100, 255, bright);
    
    strip.setPixelColor(i, color);
  }
  strip.show();
}

void effect56() {
  static float time = 0;
  time += 0.04;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float water1 = sin(i * 0.2 + time) * cos(i * 0.1 + time * 0.3);
    float water2 = cos(i * 0.15 - time * 0.5) * sin(i * 0.25 + time * 0.7);
    float water3 = sin(i * 0.3 + time * 1.1) * cos(i * 0.05 - time * 0.4);
    
    float water = (water1 + water2 + water3) / 3;
    water = water * 0.5 + 0.5;
    
    uint8_t b = (uint8_t)(150 + 105 * water);
    uint8_t g = (uint8_t)(100 + 80 * water);
    uint8_t r = (uint8_t)(0 + 50 * water);
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void effect57() {
  static uint16_t hue = 0;
  static float time = 0;
  hue += 88;
  time += 0.01;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float x = i / (float)NUM_LEDS;
    
    float r = sin(x * 15 + time * 3) * 0.5 + 0.5;
    float g = sin(x * 15 + time * 3 + 2) * 0.5 + 0.5;
    float b = sin(x * 15 + time * 3 + 4) * 0.5 + 0.5;
    
    float envelope = sin(x * 3.14);
    r *= envelope;
    g *= envelope;
    b *= envelope;
    
    strip.setPixelColor(i, strip.Color((uint8_t)(r*255), (uint8_t)(g*255), (uint8_t)(b*255)));
  }
  strip.show();
}

void effect58() {
  static uint16_t hue = 0;
  static float rotation = 0;
  hue += 120;
  rotation += 0.09;
  
  for(int i = 0; i < NUM_LEDS; i++) {
    float radians = i * 0.5 + rotation;
    
    float r = pow(sin(radians), 3);
    float g = pow(sin(radians + 2.094), 3);
    float b = pow(sin(radians + 4.188), 3);
    
    r = max(0.0f, r);
    g = max(0.0f, g);
    b = max(0.0f, b);
    
    strip.setPixelColor(i, strip.Color((uint8_t)(r*255), (uint8_t)(g*255), (uint8_t)(b*255)));
  }
  strip.show();
}

void effect59() {
   static unsigned long massivePrevMillis = 0;
  static uint16_t massiveHue1 = 0;
  static uint16_t massiveHue2 = 32768;
  static uint16_t massiveHue3 = 16384;
  static uint16_t massiveHue4 = 49152;
  static uint16_t massiveHue5 = 8192;
  static uint8_t breathPhase = 0;
  static float cometPos1 = 0, cometPos2 = 15, cometPos3 = 30, cometPos4 = 45;
  static float cometDir1 = 1, cometDir2 = -1, cometDir3 = 1, cometDir4 = -1;
  static uint8_t twinklePhase[60];
  static float ripplePos[3] = {0, 20, 40};
  static float rippleDir[3] = {1, 1, 1};
  static uint8_t firePhase = 0;
  static uint16_t plasmaPhase = 0;
  static float waveOffset1 = 0, waveOffset2 = 2.094, waveOffset3 = 4.188;
  static uint8_t chaserPos1 = 0, chaserPos2 = 20, chaserPos3 = 40;
  static bool chaserDir1 = true, chaserDir2 = true, chaserDir3 = true;
  static uint8_t scannerPos = 0;
  static bool scannerDir = true;
  static uint16_t cylonHue = 0;
  static float sinePhase1 = 0, sinePhase2 = 1.57, sinePhase3 = 3.14, sinePhase4 = 4.71;
  static uint16_t matrixPhase = 0;
  static uint8_t pulsePhase = 0;
  static float meteorPos[5] = {5, 17, 29, 41, 53};
  static float meteorSpeed[5] = {1.2, 0.8, 1.5, 0.9, 1.1};
  static uint8_t meteorBright[5] = {255, 200, 150, 180, 220};
  static uint16_t auroraPhase = 0;
  static uint8_t sparklePos[20];
  static uint8_t sparkleBright[20];
  static uint8_t sparkleDecay[20];
  static bool sparkleInit = false;
  
  if(!sparkleInit) {
    for(int i = 0; i < 20; i++) {
      sparklePos[i] = random(NUM_LEDS);
      sparkleBright[i] = 0;
      sparkleDecay[i] = random(5, 15);
    }
    sparkleInit = true;
  }
  
  if(millis() - massivePrevMillis < 15) return;
  massivePrevMillis = millis();
  
  massiveHue1 += 128;
  massiveHue2 += 96;
  massiveHue3 += 160;
  massiveHue4 += 192;
  massiveHue5 += 64;
  breathPhase += 2;
  plasmaPhase += 8;
  waveOffset1 += 0.15;
  waveOffset2 += 0.12;
  waveOffset3 += 0.18;
  sinePhase1 += 0.1;
  sinePhase2 += 0.08;
  sinePhase3 += 0.12;
  sinePhase4 += 0.09;
  matrixPhase += 64;
  pulsePhase += 3;
  auroraPhase += 32;
  cylonHue += 256;
  
  uint8_t breathBright = (uint8_t)(128 + 127 * sin(breathPhase * 0.02));
  
  cometPos1 += cometDir1 * 0.8;
  cometPos2 += cometDir2 * 0.6;
  cometPos3 += cometDir3 * 0.7;
  cometPos4 += cometDir4 * 0.9;
  if(cometPos1 >= NUM_LEDS) cometDir1 = -1;
  if(cometPos1 <= 0) cometDir1 = 1;
  if(cometPos2 >= NUM_LEDS) cometDir2 = -1;
  if(cometPos2 <= 0) cometDir2 = 1;
  if(cometPos3 >= NUM_LEDS) cometDir3 = -1;
  if(cometPos3 <= 0) cometDir3 = 1;
  if(cometPos4 >= NUM_LEDS) cometDir4 = -1;
  if(cometPos4 <= 0) cometDir4 = 1;
  
  for(int i = 0; i < 3; i++) {
    ripplePos[i] += rippleDir[i] * 0.5;
    if(ripplePos[i] >= NUM_LEDS - 10 || ripplePos[i] <= 10) rippleDir[i] *= -1;
  }
  
  scannerPos += scannerDir ? 1 : -1;
  if(scannerPos >= NUM_LEDS - 1) scannerDir = false;
  if(scannerPos <= 0) scannerDir = true;
  
  if(chaserDir1) { chaserPos1++; if(chaserPos1 >= NUM_LEDS/3) chaserDir1 = false; }
  else { chaserPos1--; if(chaserPos1 == 0) chaserDir1 = true; }
  if(chaserDir2) { chaserPos2++; if(chaserPos2 >= NUM_LEDS*2/3) chaserDir2 = false; }
  else { chaserPos2--; if(chaserPos2 <= NUM_LEDS/3) chaserDir2 = true; }
  if(chaserDir3) { chaserPos3++; if(chaserPos3 >= NUM_LEDS) chaserDir3 = false; }
  else { chaserPos3--; if(chaserPos3 <= NUM_LEDS*2/3) chaserDir3 = true; }
  
  for(int i = 0; i < 5; i++) {
    meteorPos[i] += meteorSpeed[i];
    if(meteorPos[i] >= NUM_LEDS) {
      meteorPos[i] = 0;
      meteorBright[i] = 200 + random(55);
    }
  }
  
  if(random(100) < 15) {
    for(int i = 0; i < 20; i++) {
      if(sparkleBright[i] == 0) {
        sparklePos[i] = random(NUM_LEDS);
        sparkleBright[i] = 255;
        sparkleDecay[i] = random(8, 20);
        break;
      }
    }
  }
  
  for(int i = 0; i < NUM_LEDS; i++) {
    uint8_t hueVal1 = (massiveHue1 / 256) + (i * 12);
    uint8_t hueVal2 = (massiveHue2 / 256) + (i * 8);
    uint8_t hueVal3 = (massiveHue3 / 256) - (i * 6);
    uint8_t hueVal4 = (massiveHue4 / 256) + (i * 10);
    uint8_t hueVal5 = (massiveHue5 / 256) - (i * 14);
    
    uint32_t color1 = strip.ColorHSV(hueVal1 * 256, 255, breathBright);
    uint32_t color2 = strip.ColorHSV(hueVal2 * 256, 200, 255);
    uint32_t color3 = strip.ColorHSV(hueVal3 * 256, 180, 200);
    uint32_t color4 = strip.ColorHSV(hueVal4 * 256, 220, 230);
    uint32_t color5 = strip.ColorHSV(hueVal5 * 256, 190, 210);
    
    uint8_t r1 = (color1 >> 16) & 0xFF;
    uint8_t g1 = (color1 >> 8) & 0xFF;
    uint8_t b1 = color1 & 0xFF;
    uint8_t r2 = (color2 >> 16) & 0xFF;
    uint8_t g2 = (color2 >> 8) & 0xFF;
    uint8_t b2 = color2 & 0xFF;
    uint8_t r3 = (color3 >> 16) & 0xFF;
    uint8_t g3 = (color3 >> 8) & 0xFF;
    uint8_t b3 = color3 & 0xFF;
    uint8_t r4 = (color4 >> 16) & 0xFF;
    uint8_t g4 = (color4 >> 8) & 0xFF;
    uint8_t b4 = color4 & 0xFF;
    uint8_t r5 = (color5 >> 16) & 0xFF;
    uint8_t g5 = (color5 >> 8) & 0xFF;
    uint8_t b5 = color5 & 0xFF;
    
    int r = (r1 + r2 + r3 + r4 + r5) / 5;
    int g = (g1 + g2 + g3 + g4 + g5) / 5;
    int b = (b1 + b2 + b3 + b4 + b5) / 5;
    
    float sineVal1 = sin(i * 0.3 + sinePhase1) * 0.5 + 0.5;
    float sineVal2 = sin(i * 0.2 + sinePhase2) * 0.5 + 0.5;
    float sineVal3 = sin(i * 0.4 + sinePhase3) * 0.5 + 0.5;
    
    r = (int)(r * (0.7 + 0.3 * sineVal1));
    g = (int)(g * (0.7 + 0.3 * sineVal2));
    b = (int)(b * (0.7 + 0.3 * sineVal3));
    
    float plasma1 = sin(i * 0.1 + plasmaPhase * 0.01) * 128 + 128;
    float plasma2 = cos(i * 0.15 - plasmaPhase * 0.008) * 128 + 128;
    float plasma3 = sin(i * 0.08 + plasmaPhase * 0.012) * 128 + 128;
    int plasmaVal = (int)((plasma1 + plasma2 + plasma3) / 3);
    
    r = (r + plasmaVal) / 2;
    g = (int)(g + plasmaVal * 0.8) / 2;
    b = (int)(b + plasmaVal * 1.2) / 2;
    
    float cometDist1 = abs(i - cometPos1);
    float cometDist2 = abs(i - cometPos2);
    
    if(cometDist1 < 8) {
      uint8_t cometBright = (uint8_t)(255 * (1 - cometDist1 / 8));
      uint32_t cometColor = strip.ColorHSV(massiveHue1, 255, cometBright);
      r = (int)blend(r, (cometColor >> 16) & 0xFF, 0.5);
      g = (int)blend(g, (cometColor >> 8) & 0xFF, 0.5);
      b = (int)blend(b, cometColor & 0xFF, 0.5);
    }
    if(cometDist2 < 8) {
      uint8_t cometBright = (uint8_t)(255 * (1 - cometDist2 / 8));
      uint32_t cometColor = strip.ColorHSV(massiveHue2, 255, cometBright);
      r = (int)blend(r, (cometColor >> 16) & 0xFF, 0.4);
      g = (int)blend(g, (cometColor >> 8) & 0xFF, 0.4);
      b = (int)blend(b, cometColor & 0xFF, 0.4);
    }
    
    twinklePhase[i] += random(1, 5);
    uint8_t twinkleVal = (uint8_t)(128 + 127 * sin(twinklePhase[i] * 0.05 + i));
    r = (r * twinkleVal) >> 8;
    g = (g * twinkleVal) >> 8;
    b = (b * twinkleVal) >> 8;
    
    for(int rp = 0; rp < 3; rp++) {
      float rippleDist = abs(i - ripplePos[rp]);
      if(rippleDist < 15) {
        float rippleAmp = sin(rippleDist * 0.5) * (1 - rippleDist / 15);
        r = min(255, r + (int)(50 * rippleAmp));
        g = min(255, g + (int)(30 * rippleAmp));
        b = min(255, b + (int)(70 * rippleAmp));
      }
    }
    
    uint8_t fireFlicker = (uint8_t)(200 + 55 * sin(i * 0.5 + firePhase * 0.1));
    firePhase++;
    if(i < NUM_LEDS/4) {
      r = (r + fireFlicker) / 2;
      g = (g + fireFlicker/2) / 2;
    }
    
    float wave1 = sin(i * 0.3 + waveOffset1) * 0.5 + 0.5;
    float wave2 = sin(i * 0.2 + waveOffset2) * 0.5 + 0.5;
    float wave3 = cos(i * 0.25 + waveOffset3) * 0.5 + 0.5;
    int waveBoost = (int)((wave1 + wave2 + wave3) * 42);
    r = min(255, r + waveBoost/3);
    g = min(255, g + waveBoost/2);
    b = min(255, b + waveBoost);
    
    if(i == chaserPos1 || i == chaserPos1-1 || i == chaserPos1+1) {
      r = 255; g = 255; b = 255;
    }
    if(i == chaserPos2 || i == chaserPos2-1 || i == chaserPos2+1) {
      uint32_t chaseColor = strip.ColorHSV(massiveHue3, 255, 255);
      r = (chaseColor >> 16) & 0xFF;
      g = (chaseColor >> 8) & 0xFF;
      b = chaseColor & 0xFF;
    }
    
    if(i == scannerPos || i == scannerPos-2 || i == scannerPos+2 || i == scannerPos-4 || i == scannerPos+4) {
      uint8_t scannerBright = (uint8_t)(255 - abs(i - scannerPos) * 25);
      uint32_t scanColor = strip.ColorHSV(cylonHue, 255, scannerBright);
      r = blend(r, (scanColor >> 16) & 0xFF, 0.7);
      g = blend(g, (scanColor >> 8) & 0xFF, 0.7);
      b = blend(b, scanColor & 0xFF, 0.7);
    }
    
    if(i % 3 == 0) {
      uint8_t matrixVal = (uint8_t)(128 + 127 * sin(i * 0.5 + matrixPhase * 0.01));
      r = (r * 2 + 0 * matrixVal) / 3;
      g = (g * 1 + 255 * matrixVal) / 3;
      b = (b * 2 + 0 * matrixVal) / 3;
    }
    
    float pulseVal = sin(i * 0.4 - pulsePhase * 0.05) * 0.5 + 0.5;
    pulseVal = pulseVal * pulseVal;
    r = (int)(r * (0.8 + 0.4 * pulseVal));
    g = (int)(g * (0.8 + 0.4 * pulseVal));
    b = (int)(b * (0.8 + 0.4 * pulseVal));
    
    for(int m = 0; m < 5; m++) {
      float meteorDist = i - meteorPos[m];
      if(meteorDist >= 0 && meteorDist < 6) {
        uint8_t meteorGlow = (uint8_t)(meteorBright[m] * (1 - meteorDist / 6));
        uint32_t meteorColor = strip.ColorHSV(massiveHue1 + m * 10000, 255, meteorGlow);
        r = blend(r, (meteorColor >> 16) & 0xFF, 0.6);
        g = blend(g, (meteorColor >> 8) & 0xFF, 0.6);
        b = blend(b, meteorColor & 0xFF, 0.6);
      }
    }
    
    float auroraVal1 = sin(i * 0.15 + auroraPhase * 0.003) * 0.5 + 0.5;
    float auroraVal2 = cos(i * 0.12 - auroraPhase * 0.004) * 0.5 + 0.5;
    float auroraVal3 = sin(i * 0.18 + auroraPhase * 0.005) * 0.5 + 0.5;
    uint8_t auroraR = (uint8_t)(50 * auroraVal1);
    uint8_t auroraG = (uint8_t)(180 * auroraVal2);
    uint8_t auroraB = (uint8_t)(100 * auroraVal3);
    r = min(255, r + auroraR);
    g = min(255, g + auroraG);
    b = min(255, b + auroraB);
    
    for(int s = 0; s < 20; s++) {
      if(sparkleBright[s] > 0) {
        if(i == sparklePos[s]) {
          r = 255; g = 255; b = 255;
        }
        int sparkleDist = abs((int)i - sparklePos[s]);
        if(sparkleDist < 3) {
          uint8_t sparkleGlow = (uint8_t)(sparkleBright[s] * (1 - sparkleDist / 3.0) * 0.3);
          r = min(255, r + sparkleGlow);
          g = min(255, g + sparkleGlow);
          b = min(255, b + sparkleGlow);
        }
      }
    }
    
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  
  for(int i = 0; i < 20; i++) {
    if(sparkleBright[i] > 0) {
      sparkleBright[i] = max(0, sparkleBright[i] - sparkleDecay[i]);
    }
  }
  
  strip.show();
}

// Effect 60: Music Visualizer
void effect60() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int height = random(0, 4);
      uint32_t color = Wheel((i * 256 / NUM_LEDS + hueCounter) % 256);
      if (i % 4 >= (3 - height)) {
        strip.setPixelColor(i, color);
      } else {
        strip.setPixelColor(i, 0);
      }
    }
    strip.show();
    hueCounter += 5;
  }
}

// Effect 61: Rainbow Fire
void effect61() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int flicker = random(150, 255);
      int wave = sin8((i * 32) + effectCounter);
      strip.setPixelColor(i, strip.Color(flicker, (int)(wave * 0.6), (int)((255 - wave) * 0.3)));
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 62: Color Dance
void effect62() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(80);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave1 = sin8((i * 16) + effectCounter);
      int wave2 = sin8((i * 16) + effectCounter + 85);
      int wave3 = sin8((i * 16) + effectCounter + 170);
      strip.setPixelColor(i, strip.Color(wave1, wave2, wave3));
    }
    strip.show();
    effectCounter += 3;
  }
}

// Effect 63: Matrix Rain
void effect63() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(70);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      strip.setPixelColor(i, strip.Color(
        (int)(((color >> 16) & 0xFF) * 0.3),
        (int)(((color >> 8) & 0xFF) * 0.8),
        (int)((color & 0xFF) * 0.3)
      ));
    }
    if (random(5) == 0) {
      strip.setPixelColor(random(4), strip.Color(0, 255, 0));
    }
    strip.show();
  }
}

// Effect 64: Galaxy Spin
void effect64() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(60);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int spiral[16] = {0, 1, 2, 3, 7, 11, 15, 14, 13, 12, 8, 4, 5, 6, 10, 9};
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(spiral[i], Wheel((i * 256 / NUM_LEDS + hueCounter) % 256));
    }
    strip.show();
    hueCounter += 2;
  }
}

// Effect 65: Energy Pulse
void effect65() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(40);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int pulse = sin8(pulseCounter * 3);
    for (int i = 0; i < NUM_LEDS; i++) {
      int distance = abs(i - NUM_LEDS/2);
      int brightness = max(0, pulse - distance * 20);
      strip.setPixelColor(i, strip.Color(0, brightness, (int)(brightness * 0.7)));
    }
    strip.show();
    pulseCounter++;
  }
}

// Effect 66: Water Ripple
void effect66() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(60);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 12) + waveCounter);
      strip.setPixelColor(i, strip.Color(0, (int)(wave * 0.3), wave));
    }
    strip.show();
    waveCounter += 2;
  }
}

// Effect 67: Heart Beat
void effect67() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int beat = sin8(beatCounter);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(beat, 0, 0));
    }
    strip.show();
    beatCounter += 8;
    if (beatCounter >= 768) beatCounter = 0;
  }
}

// Effect 68: Christmas Lights
void effect68() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(200);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      if ((i + effectCounter) % 2 == 0) {
        strip.setPixelColor(i, strip.Color(255, 0, 0));
      } else {
        strip.setPixelColor(i, strip.Color(0, 255, 0));
      }
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 69: Fireworks
void effect69() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(150);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      strip.setPixelColor(i, strip.Color(
        (int)(((color >> 16) & 0xFF) * 0.7),
        (int)(((color >> 8) & 0xFF) * 0.7),
        (int)((color & 0xFF) * 0.7)
      ));
    }
    if (random(10) == 0) {
      int center = random(NUM_LEDS);
      for (int i = 0; i < 3; i++) {
        strip.setPixelColor((center + i) % NUM_LEDS, Wheel(random(256)));
      }
    }
    strip.show();
  }
}

// Effect 70: Plasma Ball
void effect70() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int x = i % 4;
      int y = i / 4;
      int plasma = sin8(x * 32 + effectCounter) + sin8(y * 32 + effectCounter) + sin8((x + y) * 16 + effectCounter);
      strip.setPixelColor(i, Wheel(plasma));
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 71: Lava Lamp
void effect71() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(80);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int x = i % 4;
      int lava = sin8(x * 64 + effectCounter * 2);
      strip.setPixelColor(i, strip.Color(255, (int)(lava * 0.4), (int)(lava * 0.1)));
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 72: Aurora Borealis
void effect72() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(70);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave1 = sin8((i * 8) + effectCounter);
      int wave2 = sin8((i * 8) + effectCounter + 64);
      strip.setPixelColor(i, strip.Color((int)(wave1 * 0.2), wave1, wave2));
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 73: Ocean Waves
void effect73() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(60);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 20) + waveCounter);
      strip.setPixelColor(i, strip.Color(0, (int)(wave * 0.3), wave));
    }
    strip.show();
    waveCounter += 2;
  }
}

// Effect 74: Desert Sunset
void effect74() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int y = i / 4;
      int sunset = sin8(y * 64 + effectCounter);
      strip.setPixelColor(i, strip.Color(255, (int)(sunset * 0.6), 0));
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 75: Northern Lights
void effect75() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(90);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 12) + effectCounter + random(-10, 10));
      strip.setPixelColor(i, strip.Color((int)(wave * 0.1), wave, (int)(wave * 0.5)));
    }
    strip.show();
    effectCounter++;
  }
}

// Effect 76: Rainbow Tornado
void effect76() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(40);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int spiral[16] = {0, 1, 2, 3, 7, 11, 15, 14, 13, 12, 8, 4, 5, 6, 10, 9};
    for (int i = 0; i < NUM_LEDS; i++) {
      int pos = spiral[(i + effectPosition) % 16];
      strip.setPixelColor(pos, Wheel((i * 256 / NUM_LEDS + effectCounter) % 256));
    }
    strip.show();
    effectPosition++;
    effectCounter += 5;
  }
}

// Effect 77: Color Tornado
void effect77() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int spiral[16] = {0, 1, 2, 3, 7, 11, 15, 14, 13, 12, 8, 4, 5, 6, 10, 9};
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(spiral[(i + effectPosition) % 16], currentColor);
    }
    strip.show();
    effectPosition++;
  }
}

// Effect 78: Sparkle Storm
void effect78() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      strip.setPixelColor(i, strip.Color(
        (int)(((color >> 16) & 0xFF) * 0.4),
        (int)(((color >> 8) & 0xFF) * 0.4),
        (int)((color & 0xFF) * 0.4)
      ));
    }
    for (int i = 0; i < 12; i++) {
      if (random(3) == 0) {
        strip.setPixelColor(random(NUM_LEDS), Wheel(random(256)));
      }
    }
    strip.show();
  }
}

// Effect 79: Rainbow Explosion
void effect79() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    for (int i = 0; i < 4; i++) {
      int pos1 = (8 + i) % NUM_LEDS;
      int pos2 = (7 - i) % NUM_LEDS;
      if (255 - (i * 60) > 0) {
        strip.setPixelColor(pos1, Wheel((effectCounter + i * 40) % 256));
        strip.setPixelColor(pos2, Wheel((effectCounter + i * 40 + 128) % 256));
      }
    }
    strip.show();
    effectCounter += 10;
  }
}

// White Effects 80-84
void effect80() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int intensity = sin8(effectCounter);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(
        map(intensity, 0, 255, 100, 255),
        map(intensity, 0, 255, 80, 200),
        map(intensity, 0, 255, 60, 150)
      ));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

void effect81() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(40);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int intensity = sin8(pulseCounter * 2);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(
        map(intensity, 0, 255, 80, 200),
        map(intensity, 0, 255, 100, 220),
        map(intensity, 0, 255, 120, 255)
      ));
    }
    strip.show();
    pulseCounter++;
    if (pulseCounter >= 128) pulseCounter = 0;
  }
}

void effect82() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(100);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    if (effectCounter % 2 == 0) {
      for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, strip.Color(255, 255, 255));
    } else {
      for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    }
    strip.show();
    effectCounter++;
  }
}

void effect83() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 16) + waveCounter);
      strip.setPixelColor(i, strip.Color(wave, (int)(wave * 0.9), (int)(wave * 0.8)));
    }
    strip.show();
    waveCounter++;
    if (waveCounter >= 256) waveCounter = 0;
  }
}

void effect84() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(random(50, 150));
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int flicker = random(150, 255);
    for (int i = 0; i < NUM_LEDS; i++) {
      int variation = random(-30, 30);
      strip.setPixelColor(i, strip.Color(
        constrain(255 + variation, 180, 255),
        constrain((int)(flicker * 0.6 + variation), 60, 200),
        constrain((int)(flicker * 0.2 + variation), 20, 100)
      ));
    }
    strip.show();
  }
}

// Extra Effects 85-99
void effect85() { effect1(); }
void effect86() { effect63(); }
void effect87() { effect1(); }
void effect88() { effect63(); }
void effect89() { effect1(); }
void effect90() { effect17(); }
void effect91() { effect62(); }
void effect92() { effect23(); }
void effect93() { effect1(); }
void effect94() { effect24(); }
void effect95() { effect28(); }
void effect96() { effect15(); }
void effect97() { effect63(); }
void effect98() { effect65(); }
void effect99() { effect22(); }

// ========== PREMIUM EFFECTS (100-105) WITH DEEP COLORS ==========

// Effect 100: Daylight
void effect100() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(40);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int brightness = 200 + sin8(effectCounter) / 5;
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(brightness, brightness - 20, brightness - 60));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 101: Night Light
void effect101() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(50);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int breath = sin8(effectCounter * 2);
    int blue = map(breath, 0, 255, 80, 180);
    int white = map(breath, 0, 255, 60, 140);
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(white, white + 20, blue));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 102: Star Light
void effect102() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, strip.Color(30, 30, 40));
    }
    for (int i = 0; i < 4; i++) {
      if (random(10) < 3) {
        int led = random(NUM_LEDS);
        int brightness = random(150, 255);
        strip.setPixelColor(led, strip.Color(brightness, brightness, brightness));
      }
    }
    strip.show();
  }
}

// Effect 103: Blue Candle Light
void effect103() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(random(40, 100));
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int flicker = random(100, 200);
      int variation = random(-20, 20);
      strip.setPixelColor(i, strip.Color(
        constrain((int)(flicker * 0.1 + variation), 0, 30),
        constrain((int)(flicker * 0.2 + variation), 20, 60),
        constrain((int)(flicker * 0.8 + variation), 100, 255)
      ));
    }
    strip.show();
  }
}

// Effect 104: Red Candle Light
void effect104() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(random(40, 100));
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int flicker = random(140, 240);
      int variation = random(-25, 25);
      strip.setPixelColor(i, strip.Color(
        constrain(flicker + variation, 150, 255),
        constrain((int)(flicker * 0.1 + variation), 0, 30),
        constrain((int)(flicker * 0.05 + variation), 0, 15)
      ));
    }
    strip.show();
  }
}

// Effect 105: Green Candle Light
void effect105() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(random(40, 100));
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int flicker = random(130, 230);
      int variation = random(-20, 20);
      strip.setPixelColor(i, strip.Color(
        constrain((int)(flicker * 0.05 + variation), 0, 15),
        constrain(flicker + variation, 150, 255),
        constrain((int)(flicker * 0.05 + variation), 0, 15)
      ));
    }
    strip.show();
  }
}

// ========== NEW RAINBOW MODE EFFECTS (106-110) ==========

// Effect 106: CLASS Rainbow (Classic smooth rainbow)
void effect106() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, Wheel((i * 16 + effectCounter) & 255));
    }
    strip.show();
    effectCounter++;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 107: ROSE Rainbow (Pink/Red/Magenta tones)
void effect107() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(25);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int hue = (i * 16 + effectCounter) & 255;
      if (hue < 128) {
        hue = map(hue, 0, 127, 0, 30);
      } else {
        hue = map(hue, 128, 255, 220, 255);
      }
      strip.setPixelColor(i, Wheel(hue));
    }
    strip.show();
    effectCounter += 2;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 108: FAST Rainbow (Quick cycling rainbow)
void effect108() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(5);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, Wheel((i * 20 + effectCounter * 2) & 255));
    }
    strip.show();
    effectCounter += 5;
    if (effectCounter >= 256) effectCounter = 0;
  }
}

// Effect 109: WAVE Rainbow (Flowing wave pattern)
void effect109() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(30);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 20) + waveCounter);
      strip.setPixelColor(i, Wheel(wave));
    }
    strip.show();
    waveCounter += 3;
    if (waveCounter >= 256) waveCounter = 0;
  }
}

// Effect 110: PULSE Rainbow (Breathing/pulsing rainbow)
void effect110() {
  if (!isPoweredOn) return;
  int delayTime = getEffectDelay(20);
  if (millis() - lastEffectUpdate > delayTime) {
    lastEffectUpdate = millis();
    int pulse = sin8(pulseCounter);
    for (int i = 0; i < NUM_LEDS; i++) {
      int colorVal = (i * 16 + effectCounter) & 255;
      uint32_t color = Wheel(colorVal);
      int r = (int)(((color >> 16) & 0xFF) * pulse / 255.0f);
      int g = (int)(((color >> 8) & 0xFF) * pulse / 255.0f);
      int b = (int)((color & 0xFF) * pulse / 255.0f);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    strip.show();
    effectCounter++;
    pulseCounter += 2;
    if (effectCounter >= 256) effectCounter = 0;
    if (pulseCounter >= 256) pulseCounter = 0;
  }
}

// ========== NEW HIGH-LEVEL RUNNING EFFECTS (111-120) ==========

// Effect 111: Color Chase (Single color chases around matrix)
void effect111() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(60);
  int colorDelay = getColorChangeDelay(500);
  
  static unsigned long lastColorChange = 0;
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 30;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    strip.setPixelColor(runPosition, Wheel(runColorHue));
    strip.show();
    runPosition++;
    if (runPosition >= NUM_LEDS) runPosition = 0;
  }
}

// Effect 112: Rainbow Runner (Rainbow pattern runs around matrix)
void effect112() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(50);
  int colorDelay = getColorChangeDelay(300);
  
  static unsigned long lastColorShift = 0;
  if (millis() - lastColorShift > colorDelay) {
    lastColorShift = millis();
    runColorHue += 15;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int hue = (runColorHue + i * 16) & 255;
      if (i == runPosition) {
        strip.setPixelColor(i, Wheel(hue));
      } else {
        strip.setPixelColor(i, strip.Color(0, 0, 0));
      }
    }
    strip.show();
    runPosition++;
    if (runPosition >= NUM_LEDS) runPosition = 0;
  }
}

// Effect 113: Comet Trail (Bright comet with fading trail)
void effect113() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(40);
  int colorDelay = getColorChangeDelay(400);
  
  static unsigned long lastColorChange = 0;
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 25;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (int)(((color >> 16) & 0xFF) * 0.7);
      int g = (int)(((color >> 8) & 0xFF) * 0.7);
      int b = (int)((color & 0xFF) * 0.7);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    for (int i = 0; i < 4; i++) {
      int pos = (runPosition - i + NUM_LEDS) % NUM_LEDS;
      int brightness = 255 - (i * 50);
      if (brightness > 0) {
        uint32_t color = Wheel((runColorHue + i * 10) & 255);
        int r = (int)(((color >> 16) & 0xFF) * brightness / 255.0f);
        int g = (int)(((color >> 8) & 0xFF) * brightness / 255.0f);
        int b = (int)((color & 0xFF) * brightness / 255.0f);
        strip.setPixelColor(pos, strip.Color(r, g, b));
      }
    }
    strip.show();
    runPosition++;
    if (runPosition >= NUM_LEDS + 4) runPosition = 0;
  }
}

// Effect 114: Wave Runner (Sine wave pattern runs through matrix)
void effect114() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(30);
  int colorDelay = getColorChangeDelay(200);
  
  static unsigned long lastColorChange = 0;
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 20;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int wave = sin8((i * 32) + runPhase);
      uint32_t color = Wheel((runColorHue + wave) & 255);
      int r = (int)(((color >> 16) & 0xFF) * wave / 255.0f);
      int g = (int)(((color >> 8) & 0xFF) * wave / 255.0f);
      int b = (int)((color & 0xFF) * wave / 255.0f);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    strip.show();
    runPhase += 4;
    if (runPhase >= 256) runPhase = 0;
  }
}

// Effect 115: Pixel Flow (Pixels flow in direction with color gradient)
void effect115() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(45);
  int colorDelay = getColorChangeDelay(350);
  
  static unsigned long lastColorChange = 0;
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 18;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      int hue = (runColorHue + i * 20) & 255;
      int brightness = 128 + sin8((i * 32) + runPhase) / 2;
      uint32_t color = Wheel(hue);
      int r = (int)(((color >> 16) & 0xFF) * brightness / 255.0f);
      int g = (int)(((color >> 8) & 0xFF) * brightness / 255.0f);
      int b = (int)((color & 0xFF) * brightness / 255.0f);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    strip.show();
    runPhase += 3;
    if (runPhase >= 256) runPhase = 0;
  }
}

// Effect 116: Meteor Shower (Multiple meteors running simultaneously)
void effect116() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(35);
  int colorDelay = getColorChangeDelay(250);
  
  static unsigned long lastColorChange = 0;
  static int meteorPositions[3] = {0, 5, 10};
  
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 22;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (int)(((color >> 16) & 0xFF) * 0.65);
      int g = (int)(((color >> 8) & 0xFF) * 0.65);
      int b = (int)((color & 0xFF) * 0.65);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    for (int m = 0; m < 3; m++) {
      for (int i = 0; i < 4; i++) {
        int pos = (meteorPositions[m] - i + NUM_LEDS) % NUM_LEDS;
        int brightness = 255 - (i * 55);
        if (brightness > 0) {
          uint32_t color = Wheel((runColorHue + m * 60 + i * 15) & 255);
          int r = (int)(((color >> 16) & 0xFF) * brightness / 255.0f);
          int g = (int)(((color >> 8) & 0xFF) * brightness / 255.0f);
          int b = (int)((color & 0xFF) * brightness / 255.0f);
          strip.setPixelColor(pos, strip.Color(r, g, b));
        }
      }
      meteorPositions[m]++;
      if (meteorPositions[m] >= NUM_LEDS + 4) meteorPositions[m] = 0;
    }
    strip.show();
  }
}

// Effect 117: Sparkle Run (Running sparkle effect with color changes)
void effect117() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(25);
  int colorDelay = getColorChangeDelay(300);
  
  static unsigned long lastColorChange = 0;
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 35;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (int)(((color >> 16) & 0xFF) * 0.5);
      int g = (int)(((color >> 8) & 0xFF) * 0.5);
      int b = (int)((color & 0xFF) * 0.5);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    for (int i = 0; i < 5; i++) {
      int pos = (runPosition + i * 3) % NUM_LEDS;
      uint32_t color = Wheel((runColorHue + i * 30) & 255);
      strip.setPixelColor(pos, color);
    }
    strip.show();
    runPosition++;
    if (runPosition >= NUM_LEDS) runPosition = 0;
  }
}

// Effect 118: Ghost Runner (Ethereal ghost-like running effect)
void effect118() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(55);
  int colorDelay = getColorChangeDelay(450);
  
  static unsigned long lastColorChange = 0;
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 12;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
    for (int i = 0; i < 5; i++) {
      int pos = (runPosition + i * 2) % NUM_LEDS;
      int brightness = 200 - (i * 35);
      if (brightness > 0) {
        uint32_t color = Wheel((runColorHue + i * 20) & 255);
        int r = (int)(((color >> 16) & 0xFF) * brightness / 255.0f);
        int g = (int)(((color >> 8) & 0xFF) * brightness / 255.0f);
        int b = (int)((color & 0xFF) * brightness / 255.0f);
        strip.setPixelColor(pos, strip.Color(r, g, b));
      }
    }
    strip.show();
    runPosition++;
    if (runPosition >= NUM_LEDS) runPosition = 0;
  }
}

// Effect 119: Strobe Chase (Strobing chase effect)
void effect119() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(20);
  int colorDelay = getColorChangeDelay(200);
  
  static unsigned long lastColorChange = 0;
  static bool strobeState = true;
  
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 40;
    if (runColorHue >= 256) runColorHue = 0;
    strobeState = !strobeState;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    if (strobeState) {
      for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
      for (int i = 0; i < 3; i++) {
        int pos = (runPosition + i * 5) % NUM_LEDS;
        strip.setPixelColor(pos, Wheel(runColorHue));
      }
    } else {
      for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
      for (int i = 0; i < 3; i++) {
        int pos = (runPosition + i * 5) % NUM_LEDS;
        strip.setPixelColor(pos, Wheel((runColorHue + 128) & 255));
      }
    }
    strip.show();
    runPosition++;
    if (runPosition >= NUM_LEDS) runPosition = 0;
  }
}

// Effect 120: Bounce Flow (Bouncing flow with color transitions)
void effect120() {
  if (!isPoweredOn) return;
  int runDelay = getRunningDelay(40);
  int colorDelay = getColorChangeDelay(280);
  
  static unsigned long lastColorChange = 0;
  static int bounceDirection = 1;
  
  if (millis() - lastColorChange > colorDelay) {
    lastColorChange = millis();
    runColorHue += 16;
    if (runColorHue >= 256) runColorHue = 0;
  }
  
  if (millis() - lastEffectUpdate > runDelay) {
    lastEffectUpdate = millis();
    for (int i = 0; i < NUM_LEDS; i++) {
      uint32_t color = strip.getPixelColor(i);
      int r = (int)(((color >> 16) & 0xFF) * 0.6);
      int g = (int)(((color >> 8) & 0xFF) * 0.6);
      int b = (int)((color & 0xFF) * 0.6);
      strip.setPixelColor(i, strip.Color(r, g, b));
    }
    for (int i = 0; i < 4; i++) {
      int pos = (runPosition + i * bounceDirection + NUM_LEDS) % NUM_LEDS;
      int brightness = 255 - (i * 45);
      if (brightness > 0) {
        uint32_t color = Wheel((runColorHue + i * 25) & 255);
        int r = (int)(((color >> 16) & 0xFF) * brightness / 255.0f);
        int g = (int)(((color >> 8) & 0xFF) * brightness / 255.0f);
        int b = (int)((color & 0xFF) * brightness / 255.0f);
        strip.setPixelColor(pos, strip.Color(r, g, b));
      }
    }
    strip.show();
    runPosition += bounceDirection;
    if (runPosition >= NUM_LEDS || runPosition < 0) {
      bounceDirection = -bounceDirection;
      runPosition += bounceDirection * 2;
    }
  }
}

// ========== SETUP ==========
void setup() {
  Serial.begin(115200);
  Serial.println("\n\n======================================");
  Serial.println("   LED MATRIX CONTROLLER V2.0");
  Serial.println("   WITH 10 HIGH-LEVEL RUNNING EFFECTS");
  Serial.println("   AND 30 HIGH-QUALITY EFFECTS (30-59)");
  Serial.println("======================================");
  
  stackCanary = STACK_CANARY;
  systemStartTime = millis();
  
  strip.begin();
  strip.show();
  strip.setBrightness(currentBrightness);
  
  // Quick initialization test
  for (int i = 0; i < NUM_LEDS; i++) {
    strip.setPixelColor(i, strip.Color(135, 206, 235));
  }
  strip.show();
  delay(100);
  
  // WiFi Setup
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  WiFi.setOutputPower(15.5);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, gateway, subnet);
  wifi_set_phy_mode(PHY_MODE_11N);
  wifi_set_channel(6);
  
  bool apStarted = WiFi.softAP(ssid, password);
  
  if (!apStarted) {
    Serial.println("CRITICAL: Failed to start AP! Retrying...");
    delay(1000);
    ESP.restart();
  }
  
  Serial.println("======================================");
  Serial.println("Access Point Started Successfully");
  Serial.println("======================================");
  Serial.print("SSID: ");
  Serial.println(ssid);
  Serial.print("Password: ");
  Serial.println(password);
  Serial.print("IP Address: ");
  Serial.println(WiFi.softAPIP());
  Serial.println("======================================");
  
  // Web Server Routes
  webServer.on("/", handleRoot);
  webServer.on("/ping", handlePing);
  webServer.on("/handshake", handleHandshake);
  webServer.on("/color", handleColor);
  webServer.on("/rgb", handleRGB);
  webServer.on("/rgbw", handleRGBW);
  webServer.on("/speed", handleSpeed);
  webServer.on("/rainbow", handleRainbow);
  webServer.on("/brightness", handleBrightness);
  webServer.on("/toggle", handleToggle);
  webServer.on("/effect", handleEffect);
  webServer.on("/status", handleStatus);
  webServer.on("/reset", handleReset);
  
  // NEW: Running effect routes
  webServer.on("/running", handleRunning);
  webServer.on("/runningSpeed", handleRunningSpeed);
  webServer.on("/colorChangeSpeed", handleColorChangeSpeed);
  
  webServer.onNotFound(handleNotFound);
  
  webServer.begin();
  
  Serial.println("HTTP Server Started");
  Serial.println("NEW: 30 High-Quality Effects (30-59) active!");
  Serial.println("NEW: 10 High-Level Running Effects (111-120) active!");
  Serial.println("WiFi Name: IPIXEL");
  Serial.println("Waiting for app connection...");
  Serial.println("======================================");
  
  ESP.wdtEnable(8000);
  wdtTicker.attach(2, resetWatchdog);
  
  Serial.println("System ready! Total 121 effects available.");
  Serial.println("======================================");
}

// ========== MAIN LOOP ==========
void loop() {
  feedWatchdog();
  
  static unsigned long lastStackCheck = 0;
  if (millis() - lastStackCheck > 10000) {
    lastStackCheck = millis();
    checkStack();
  }
  
  checkMemory();
  
  webServer.handleClient();
  
  if (isPoweredOn) {
    if (isRunningEffectActive) {
      switch(currentEffect) {
        case 111: effect111(); break;
        case 112: effect112(); break;
        case 113: effect113(); break;
        case 114: effect114(); break;
        case 115: effect115(); break;
        case 116: effect116(); break;
        case 117: effect117(); break;
        case 118: effect118(); break;
        case 119: effect119(); break;
        case 120: effect120(); break;
        default: 
          isRunningEffectActive = false;
          isEffectRunning = true;
          break;
      }
    } else if (isEffectRunning) {
      switch(currentEffect) {
        case 0: effect0(); break;
        case 1: effect1(); break;
        case 2: effect2(); break;
        case 3: effect3(); break;
        case 4: effect4(); break;
        case 5: effect5(); break;
        case 6: effect6(); break;
        case 7: effect7(); break;
        case 8: effect8(); break;
        case 9: effect9(); break;
        case 10: effect10(); break;
        case 11: effect11(); break;
        case 12: effect12(); break;
        case 13: effect13(); break;
        case 14: effect14(); break;
        case 15: effect15(); break;
        case 16: effect16(); break;
        case 17: effect17(); break;
        case 18: effect18(); break;
        case 19: effect19(); break;
        case 20: effect20(); break;
        case 21: effect21(); break;
        case 22: effect22(); break;
        case 23: effect23(); break;
        case 24: effect24(); break;
        case 25: effect25(); break;
        case 26: effect26(); break;
        case 27: effect27(); break;
        case 28: effect28(); break;
        case 29: effect29(); break;
        case 30: effect30(); break;
        case 31: effect31(); break;
        case 32: effect32(); break;
        case 33: effect33(); break;
        case 34: effect34(); break;
        case 35: effect35(); break;
        case 36: effect36(); break;
        case 37: effect37(); break;
        case 38: effect38(); break;
        case 39: effect39(); break;
        case 40: effect40(); break;
        case 41: effect41(); break;
        case 42: effect42(); break;
        case 43: effect43(); break;
        case 44: effect44(); break;
        case 45: effect45(); break;
        case 46: effect46(); break;
        case 47: effect47(); break;
        case 48: effect48(); break;
        case 49: effect49(); break;
        case 50: effect50(); break;
        case 51: effect51(); break;
        case 52: effect52(); break;
        case 53: effect53(); break;
        case 54: effect54(); break;
        case 55: effect55(); break;
        case 56: effect56(); break;
        case 57: effect57(); break;
        case 58: effect58(); break;
        case 59: effect59(); break;
        case 60: effect60(); break;
        case 61: effect61(); break;
        case 62: effect62(); break;
        case 63: effect63(); break;
        case 64: effect64(); break;
        case 65: effect65(); break;
        case 66: effect66(); break;
        case 67: effect67(); break;
        case 68: effect68(); break;
        case 69: effect69(); break;
        case 70: effect70(); break;
        case 71: effect71(); break;
        case 72: effect72(); break;
        case 73: effect73(); break;
        case 74: effect74(); break;
        case 75: effect75(); break;
        case 76: effect76(); break;
        case 77: effect77(); break;
        case 78: effect78(); break;
        case 79: effect79(); break;
        case 80: effect80(); break;
        case 81: effect81(); break;
        case 82: effect82(); break;
        case 83: effect83(); break;
        case 84: effect84(); break;
        case 85: effect85(); break;
        case 86: effect86(); break;
        case 87: effect87(); break;
        case 88: effect88(); break;
        case 89: effect89(); break;
        case 90: effect90(); break;
        case 91: effect91(); break;
        case 92: effect92(); break;
        case 93: effect93(); break;
        case 94: effect94(); break;
        case 95: effect95(); break;
        case 96: effect96(); break;
        case 97: effect97(); break;
        case 98: effect98(); break;
        case 99: effect99(); break;
        case 100: effect100(); break;
        case 101: effect101(); break;
        case 102: effect102(); break;
        case 103: effect103(); break;
        case 104: effect104(); break;
        case 105: effect105(); break;
        case 106: effect106(); break;
        case 107: effect107(); break;
        case 108: effect108(); break;
        case 109: effect109(); break;
        case 110: effect110(); break;
        default: effect0(); break;
      }
    } else {
      effect0();
      delay(50);
    }
  } else {
    for (int i = 0; i < NUM_LEDS; i++) {
      strip.setPixelColor(i, 0);
    }
    strip.show();
    delay(50);
  }
  
  delay(1);
}