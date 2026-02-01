#define BLINKY_DIAG         1
#define COMM_LED_PIN       LED_BUILTIN
#define RST_BUTTON_PIN     15
#include <BlinkyPicoW.h>

struct CubeSetting
{
  uint16_t ledWrite;
  uint16_t publishInterval;
};
CubeSetting setting;

struct CubeReading
{
  uint16_t ledRead;
};
CubeReading reading;

unsigned long lastPublishTime;

void setupBlinky()
{
  if (BLINKY_DIAG > 0)
  {
    Serial.begin(9600);
    delay(5000);
  }
  
  boolean  useFlashStorage = false;
  
/**/  
  BlinkyPicoW.setSsid("Blinky-Lite");
  BlinkyPicoW.setWifiPassword("SwedishChef");
  BlinkyPicoW.setMqttServer("192.168.0.104");
  BlinkyPicoW.setMqttUsername("blinkybox-demo");
  BlinkyPicoW.setMqttPassword("areallybadpassword");
  BlinkyPicoW.setBox("blinkybox-demo");
  BlinkyPicoW.setTrayType("picoW");
  BlinkyPicoW.setTrayName("picoW-02");
  BlinkyPicoW.setCubeType("cube");
/**/ 
 
  BlinkyPicoW.setMqttKeepAlive(15);
  BlinkyPicoW.setMqttSocketTimeout(4);
  BlinkyPicoW.setMqttPort(1883);
  BlinkyPicoW.setMqttLedFlashMs(100);
  BlinkyPicoW.setHdwrWatchdogMs(8000);
  BlinkyPicoW.setRouterDelay(10000);

  BlinkyPicoW.begin(BLINKY_DIAG, COMM_LED_PIN, RST_BUTTON_PIN, useFlashStorage, sizeof(setting), sizeof(reading));
}

void setupCube()
{
  pinMode(12, OUTPUT);
  analogWrite(12, 0);
  setting.ledWrite = 0;
  reading.ledRead = 0;
  analogWrite(12, setting.ledWrite);

  setting.publishInterval = 20000;
  lastPublishTime = millis(); 
}
void loopCube()
{
  unsigned long now = millis();
  reading.ledRead = analogRead(A0);
  if ((now - lastPublishTime) > setting.publishInterval)
  {
    lastPublishTime = now;
    boolean successful = BlinkyPicoW.publishCubeData((uint8_t*) &setting, (uint8_t*) &reading, false);
  }

  boolean newSettings = BlinkyPicoW.retrieveCubeSetting((uint8_t*) &setting);
}
