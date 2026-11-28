#include <ArduinoJson.h>
#include "BlinkyPicoWMqtt.h"
BearSSL::WiFiClientSecure secureClient;
BearSSL::PublicKey* brokerKey = nullptr;
WiFiClient g_wifiClient;

BlinkyPicoWMqtt::BlinkyPicoWMqtt(PubSubClient* pmqttClient)
{
  m_pmqttClient = pmqttClient;
  m_sizeofMqttDataHeader = sizeof(m_mqttDataHeader);
  m_mqttDataHeader.state = 1;
  m_mqttDataHeader.forceArchiveData = 0;
  m_mqttDataHeader.watchdog = 0;
  for (int ii = 0; ii < 6; ++ ii)
  {
    m_mqttDataHeader.deviceMac[ii] = 0;
    m_mqttDataHeader.routerMac[ii] = 0;
  }
}
void BlinkyPicoWMqtt::begin(int chattyCathy, int commLEDPin, int resetButtonPin, size_t cubeSetting, size_t cubeReading)
{
  m_initSettings = true;
  m_mqttDataHeader.state = 1;
  m_mqttConnected = false;
  m_chattyCathy = false;
  if (chattyCathy > 0) m_chattyCathy = true;
  m_commLEDPin = commLEDPin;
  pinMode(m_commLEDPin, OUTPUT);
  setCommLEDPin(false);
  m_resetButtonPin = resetButtonPin;
  if (m_resetButtonPin > 0 )
  { 
    pinMode(m_resetButtonPin, INPUT);
  }

  rp2040.wdt_begin(m_hdwrWatchdogMs);

  m_sizeofCubeSetting = cubeSetting;
  m_sizeofCubeReading = cubeReading;
  size_t sizeOfSendData = m_sizeofCubeSetting + m_sizeofCubeReading + m_sizeofMqttDataHeader;
  size_t sizeOfRecvData = m_sizeofCubeSetting + 2 * m_sizeofCubeReading + m_sizeofMqttDataHeader;
  m_pcubeDataSend = new (std::nothrow) uint8_t [sizeOfSendData];
  m_pcubeDataRecv = new (std::nothrow) uint8_t [sizeOfRecvData];

  m_cubeHasDataToRead = false;
  m_mqttHasDataToRead = false;

  int idot = 0;
  while (idot < STARTUP_DELAY)
  {
    delay(50);
    rp2040.wdt_reset();;
    idot = idot + 50;
    setCommLEDPin(!m_commLEDState);
  }
  setCommLEDPin(false);
  if (m_chattyCathy)
  {
    Serial.println("");
    Serial.println("Beginning blinkyPicoW");
    Serial.print("Size of Send data: ");
    Serial.print(sizeOfSendData);
    Serial.println(" bytes");
    Serial.print("Size of Recv data: ");
    Serial.print(sizeOfRecvData);
    Serial.println(" bytes");
  }
  if ((m_pcubeDataSend == nullptr) || (m_pcubeDataRecv == nullptr))
  {
    if (m_chattyCathy) Serial.println("MQTT Memory not allocated!!!");
  }
  if (m_chattyCathy)
  {
    Serial.println(" ");
    Serial.println("Reading key file");
  }
  LittleFS.begin();

  File keyFile = LittleFS.open("/pubkey", "r");

  if (!keyFile) 
  {
    if (m_chattyCathy) Serial.println("    Cannot open /pubkey.");
  }
  else
  {
    String keyPem = keyFile.readString();
    keyFile.close();

    if (keyPem.length() == 0)
    {
      if (m_chattyCathy) Serial.println("    /pubkey is empty.");
    }
    else
    {
      brokerKey = new BearSSL::PublicKey(keyPem.c_str());
      secureClient.setKnownKey(brokerKey);
      if (m_chattyCathy) Serial.println("    Loaded /pubkey into secureClient.");
    }
  }

  if (m_chattyCathy)
  {
    Serial.println(" ");
    Serial.println("Reading creds.json file");
    Serial.println("    Data:");
  }
  
  File file = LittleFS.open("/creds.json", "r");
  JsonDocument credentials;
  DeserializationError jsonError = deserializeJson(credentials, file);
  if (file) file.close();

  // Validate required fields and types.
  bool credentialsValid =
    !jsonError &&
    !credentials.overflowed() &&
    credentials["version"].is<int>() &&
    credentials["version"].as<int>() == 1 &&
    credentials["device_serial"].is<const char*>() &&
    credentials["device_type"].is<const char*>() &&
    credentials["box"].is<const char*>() &&
    credentials["tray_type"].is<const char*>() &&
    credentials["tray_name"].is<const char*>() &&
    credentials["wifi"]["ssid"].is<const char*>() &&
    credentials["wifi"]["password"].is<const char*>() &&
    credentials["mqtt"]["server"].is<const char*>() &&
    credentials["mqtt"]["username"].is<const char*>() &&
    credentials["mqtt"]["password"].is<const char*>();

  String deviceType = credentials["device_type"] | "";
  credentialsValid = credentialsValid &&
    (deviceType == "cube" || deviceType == "blinky-hub") &&
    String(credentials["device_serial"] | "").length() > 0 &&
    String(credentials["tray_type"] | "").length() > 0 &&
    String(credentials["tray_name"] | "").length() > 0;

  if (!credentialsValid)
  {
    if (m_chattyCathy)
      Serial.println("Invalid or unreadable credentials JSON; MQTT disabled.");
    m_mqttReady = false;
    // Wait for the watchdog to reboot the Pico.
    while (true)
    {
      delay(100);
    }
  }

  m_deviceSerial = credentials["device_serial"].as<String>();
  m_cubeType = deviceType;
  m_box = credentials["box"].as<String>();
  m_trayType = credentials["tray_type"].as<String>();
  m_trayName = credentials["tray_name"].as<String>();
  m_ssid = credentials["wifi"]["ssid"].as<String>();
  m_wifiPassword = credentials["wifi"]["password"].as<String>();
  m_mqttServer = credentials["mqtt"]["server"].as<String>();
  m_mqttUsername = credentials["mqtt"]["username"].as<String>();
  m_mqttPassword = credentials
["mqtt"]["password"].as<String>(); {
  }


  m_mqttSubscribeTopic = m_box + "/" + m_cubeType + "/" + m_trayType + "/" + m_trayName + "/setting";
  m_mqttPublishTopic   = m_box + "/" + m_cubeType + "/" + m_trayType + "/" + m_trayName + "/reading";
  if (m_chattyCathy)
  {
    Serial.println("    Variables:");
    Serial.print("        m_ssid:             ");
    Serial.println(m_ssid);
    Serial.print("        wifiPassword:       ");
    Serial.println(m_wifiPassword);
    Serial.print("        mqttServer:         ");
    Serial.println(m_mqttServer);
    Serial.print("        mqttUsername:       ");
    Serial.println(m_mqttUsername);
    Serial.print("        mqttPassword:       ");
    Serial.println(m_mqttPassword);
    Serial.print("        trayType:           ");
    Serial.println(m_trayType);
    Serial.print("        trayName:           ");
    Serial.println(m_trayName);
    Serial.print("        cubeType            ");
    Serial.println(m_cubeType);
    Serial.print("        mqttPublishTopic:   ");
    Serial.println(m_mqttPublishTopic);
    Serial.print("        mqttSubscribeTopic: ");
    Serial.println(m_mqttSubscribeTopic);
    Serial.println("");
  }

  m_mqttReady = false;

  if (m_cubeType == "cube")
  {
    m_pmqttClient->setClient(g_wifiClient);
    m_mqttPort = 1883;
    m_mqttReady = true;
  }
  else if (m_cubeType == "blinky-hub")
  {
    if (brokerKey != nullptr)
    {
      m_pmqttClient->setClient(secureClient);
      m_mqttPort = 8883;
      m_mqttReady = true;
    }
    else if (m_chattyCathy)
    {
      Serial.println("MQTT stopped: public key was not loaded.");
    }
  }
  else if (m_chattyCathy)
  {
    Serial.println("MQTT stopped: unknown cube type.");
  }

  m_pmqttClient->setServer(m_mqttServer.c_str(),m_mqttPort);
  m_pmqttClient->setCallback (mqttSubscribe);
  m_pmqttClient->setKeepAlive(m_mqttKeepAlive);
  m_pmqttClient->setSocketTimeout(m_mqttSocketTimeout); if (m_ssid.length() == 0 || m_box.length() == 0 || m_mqttServer.length() == 0) { resetButtonPressed(); } else { setup_wifi();  }
  
  return;
}
void BlinkyPicoWMqtt::resetButtonPressed()
{
  if (m_wifiAccessPointMode) return;
  setCommLEDPin(true);
  WiFi.disconnect();
  WiFi.mode(WIFI_AP);
  IPAddress local_IP(192,168,42,1);
  IPAddress gateway(192,168,42,1);
  IPAddress subnet(255,255,255,0);
  WiFi.softAPConfig(local_IP, gateway, subnet);

  WiFi.softAP(m_trayType + "-" + m_trayName);
  if (m_chattyCathy)
  {
    Serial.print("Access Point Created with IP Gateway ");
    Serial.println(WiFi.softAPIP());
  }
  m_wifiServer = new WiFiServer(80);
  m_wifiAccessPointMode = true;
  m_apStartTime = millis();
  m_wifiServer->begin();
  m_webPageServed = false;
  m_webPageRead = false;
}
void BlinkyPicoWMqtt::setup_wifi() 
{
  if (m_chattyCathy) Serial.println();
  if (m_chattyCathy) Serial.println("Starting Communications");
  setCommLEDPin(true);
  WiFi.mode(WIFI_STA); //This will non-block the wifi begin
  int itry = 0;
  while (itry < MAX_NO_CONNECTION_ATTEMPTS)
  {
    itry = itry + 1;
    m_wifiTry = itry;
    if (m_chattyCathy)
    {
      Serial.print("    Attempt: ");
      Serial.print(itry);
      Serial.print("/");
      Serial.print(MAX_NO_CONNECTION_ATTEMPTS);
      Serial.print(". Connecting to ");
      Serial.print(m_ssid);
      Serial.print(" with password: ");
      Serial.println(m_wifiPassword);
    }
  
    if (m_wifiPassword.equals("NONE"))
    {
      if (m_chattyCathy ) Serial.println("    Connecting with no password");
      WiFi.begin(m_ssid.c_str());
    }
    else
    {
      WiFi.begin(m_ssid.c_str(), m_wifiPassword.c_str());
    }
    m_wifiStatus = WL_CONNECTED + 1;
    rp2040.wdt_reset();;
    delay(1000);
    setCommLEDPin(false);
    if (m_chattyCathy) 
    {
      Serial.print("    Waiting ");
      Serial.print(WIFI_WAIT);
      Serial.print(" mS for wifi.");
    }
    int iwait = 0;
    while (iwait < WIFI_WAIT)
    {
      rp2040.wdt_reset();;
      delay(500);
      m_wifiStatus =  WiFi.status();
      if (m_wifiStatus == WL_CONNECTED) iwait = WIFI_WAIT;
      iwait = iwait + 500;
      if (m_chattyCathy) Serial.print(".");
      setCommLEDPin(!m_commLEDState);
      if (m_resetButtonPin > 0 )
      {
        if (digitalRead(m_resetButtonPin) == HIGH)
        {
          if (m_chattyCathy)
          {
            Serial.println("");
            Serial.println("Reset Button Pressed. ");
          }
          resetButtonPressed();
          return;
        }
      }
    }
    if (m_chattyCathy) Serial.println("");
    setCommLEDPin(false);
    m_wifiStatus =  WiFi.status();
    if (m_wifiStatus != WL_CONNECTED)
    {
        if (m_chattyCathy )
        {
            Serial.println("    Wifi not connected.");
            Serial.println("");
        }
    }
    else
    {
        itry = MAX_NO_CONNECTION_ATTEMPTS + 1;
    }
  }
  if (m_chattyCathy) Serial.println("");
// Delay start -  minimum of 2000 needed to get router address
  if (m_chattyCathy) Serial.print("    Waiting for router");
  setCommLEDPin(true);
  int iwait = 0; 
  while (iwait < m_routerDelay)
  {
    if (m_chattyCathy) Serial.print(".");
    rp2040.wdt_reset();;
    delay(500);
    iwait = iwait + 500;
  }
  setCommLEDPin(false);
  if (m_chattyCathy) Serial.println(" ");
// Delay end
  if ( m_wifiStatus == WL_CONNECTED)
  {
    WiFi.BSSID(m_mqttDataHeader.routerMac);
    WiFi.macAddress(m_mqttDataHeader.deviceMac);
    if (m_chattyCathy)
    {
      Serial.print("    WiFi connected with IP address: ");
      Serial.println(WiFi.localIP());
      Serial.print("    Router MAC: ");
      Serial.print(m_mqttDataHeader.routerMac[0],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.routerMac[1],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.routerMac[2],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.routerMac[3],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.routerMac[4],HEX);
      Serial.print(":");
      Serial.println(m_mqttDataHeader.routerMac[5],HEX);

      Serial.print("    Device MAC: ");
      Serial.print(m_mqttDataHeader.deviceMac[0],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.deviceMac[1],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.deviceMac[2],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.deviceMac[3],HEX);
      Serial.print(":");
      Serial.print(m_mqttDataHeader.deviceMac[4],HEX);
      Serial.print(":");
      Serial.println(m_mqttDataHeader.deviceMac[5],HEX);
      Serial.println("");
    }
    
    checkMqttConnection();     
  }
  else
  {
    if (m_chattyCathy)  Serial.println("Too many wifi attempts. Rebooting...");
    delay(1000);
   rp2040.reboot();
  }
}
void BlinkyPicoWMqtt::checkMqttConnection() 
{
  if (!m_mqttReady)
  {
    m_mqttConnected = false;
    return;
  }
  boolean connected = m_pmqttClient->connected();
  if (connected) 
  {
    m_mqttConnected = true;
    return;
  }
  m_mqttConnected = false;
  if (m_chattyCathy) 
  {
    Serial.println();
    Serial.println("Connecting to MQTT Broker");
  }
  int itry = 0;
  String mqttClientId = m_trayType + "-" + m_trayName;
  while (itry < MAX_NO_CONNECTION_ATTEMPTS)
  {
    itry = itry + 1;
    m_mqttTry = itry;
    if (m_chattyCathy) 
    {
      Serial.print("    Attempt: ");
      Serial.print(itry);
      Serial.print("/");
      Serial.print(MAX_NO_CONNECTION_ATTEMPTS);
      Serial.print(". Connecting to ");
      Serial.print(m_mqttServer);
      Serial.print(":");
      Serial.print(m_mqttPort);
      Serial.print(" with user: ");
      Serial.print(m_mqttUsername);
      Serial.print(" and password: ");
      Serial.println(m_mqttPassword);
      Serial.print("    MQTT ID: ");
      Serial.println(mqttClientId);
      delay(10);
    }
    rp2040.wdt_reset();
    connected = m_pmqttClient->connect(mqttClientId.c_str(),m_mqttUsername.c_str(), m_mqttPassword.c_str());
    rp2040.wdt_reset();
    if (connected) 
    {
      if (m_chattyCathy) Serial.println("    MQTT connected");
      m_pmqttClient->subscribe(m_mqttSubscribeTopic.c_str());
      m_mqttConnected = true;
//      m_pmqttClient->publish(m_mqttPublishTopic.c_str(),"hello world");
      return;
    }
    else
    {
      m_mqttConnected = false; 
      m_wifiStatus =  WiFi.status();
      if (m_wifiStatus != WL_CONNECTED)
      {
        if (m_chattyCathy) Serial.println("    Wifi disconnected. Restarting Wifi.");
        setup_wifi();
        return;
      }
      int mqttState = m_pmqttClient->state();
      if (m_chattyCathy) 
      {
        Serial.print("    MQTT connection");
        Serial.print(" failed, rc=");
        Serial.print(mqttState);
        Serial.print(": ");
        switch (mqttState) 
        {
          case -4:
            Serial.println("MQTT_CONNECTION_TIMEOUT");
            break;
          case -3:
            Serial.println("MQTT_CONNECTION_LOST");
            break;
          case -2:
            Serial.println("MQTT_CONNECT_FAILED");
            break;
          case -1:
            Serial.println("MQTT_DISCONNECTED");
            break;
          case 0:
            Serial.println("MQTT_CONNECTED");
            break;
          case 1:
            Serial.println("MQTT_CONNECT_BAD_PROTOCOL");
            break;
          case 2:
            Serial.println("MQTT_CONNECT_BAD_CLIENT_ID");
            break;
          case 3:
            Serial.println("MQTT_CONNECT_UNAVAILABLE");
            break;
          case 4:
            Serial.println("MQTT_CONNECT_BAD_CREDENTIALS");
            break;
          case 5:
            Serial.println("MQTT_CONNECT_UNAUTHORIZED");
            break;
          default:
            break;
        }
        Serial.print("    Waiting ");
        Serial.print(MQTT_RETRY);
        Serial.print(" mS to retry.");
      }     
      int iwait = 0;
      while (iwait < MQTT_RETRY)
      {
        rp2040.wdt_reset();;
        delay(500);
        iwait = iwait + 500;
        if (m_chattyCathy) Serial.print(".");
        setCommLEDPin(!m_commLEDState);
        if (m_resetButtonPin > 0 )
        {
          if (digitalRead(m_resetButtonPin) == HIGH)
          {
            if (m_chattyCathy)
            {
              Serial.println("");
              Serial.println("Reset Button Pressed. ");
            }
            resetButtonPressed();
            return;
          }
        }
      }
      if (m_chattyCathy) Serial.println("");
      setCommLEDPin(false);
    }
  }
  if (m_chattyCathy)  Serial.println("    Too many MQTT attempts. Rebooting...");
  delay(1000);
  rp2040.reboot();
}
void BlinkyPicoWMqtt::loop()
{
  rp2040.wdt_reset();;
  unsigned long nowTime = millis();
  if (m_wifiAccessPointMode)
  {
    setCommLEDPin(true);
    if ((unsigned long)(millis() - m_apStartTime) >= AP_TIMEOUT_MS)
    {
      if (m_chattyCathy) Serial.println("Setup timed out. Rebooting...");
      rp2040.reboot();
      return;
    }
    serveWebPage();
    readWebPage();
    rp2040.wdt_reset();;
    delay(100);
    return;
  }
// Check reset button
  if (m_resetButtonPin > 0 )
  {
    int pinValue = digitalRead(m_resetButtonPin);
    if (pinValue != m_resetButtonValue)
    {
      if((nowTime - m_resetButtonSwitchTime) > DEBOUNCE_TIME)
      {
        m_resetButtonValue = pinValue;
        m_resetButtonSwitchTime = nowTime;
        if (m_chattyCathy)
        {
          if (m_resetButtonValue == HIGH)
          {
            Serial.print("Reset Button Pressed. ");
          }
          else
          {
            Serial.println("Reset Button Released");
          }
        }
      }
    }
    if (m_resetButtonValue == HIGH)
    {
      if((nowTime - m_resetButtonSwitchTime) > RESET_TIMEOUT)
      {
        if (m_chattyCathy)
        {
          Serial.print("Reset Button held down for ");
          Serial.print(RESET_TIMEOUT);
          Serial.println(" mS");
        }
        resetButtonPressed();
        return;
      }
    }
  }
// check wifi
  m_wifiStatus =  WiFi.status();
  if (m_wifiStatus != WL_CONNECTED)
  {
    if (m_chattyCathy) Serial.println("Wifi disconnected. Restarting Wifi.");
    setup_wifi();
//    return;
  }
  if (!m_mqttReady)
  {
    delay(1);
    return;
  }  
  checkMqttConnection();
  m_pmqttClient->loop();
  if (m_cubeHasDataToRead)
  {
    if (m_chattyCathy) Serial.println("Publishing MQTT data....");
    m_mqttDataHeader.state = 0;
    if(m_initSettings) m_mqttDataHeader.state = 1;
    m_mqttDataHeader.forceArchiveData = 0;
    if(m_forceArchiveData) m_mqttDataHeader.forceArchiveData = 1;
    m_mqttDataHeader.watchdog = m_mqttDataHeader.watchdog + 1;
    if (m_mqttDataHeader.watchdog > 32765) m_mqttDataHeader.watchdog = 0;
    
    WiFi.BSSID(m_mqttDataHeader.routerMac);
    
    uint8_t* memPtr = m_pcubeDataSend;
    uint8_t* datPtr = (uint8_t*) &m_mqttDataHeader;
    for (int ii = 0; ii < m_sizeofMqttDataHeader; ++ii)
    {
      *memPtr = *datPtr;
      ++memPtr;
      ++datPtr;
    }
    int numBytes = m_sizeofCubeSetting + m_sizeofCubeReading +  m_sizeofMqttDataHeader;
    if (m_chattyCathy) 
    {
      uint8_t* ptr = m_pcubeDataSend;
      for (int ii = 0; ii < numBytes; ++ii)
      {
        Serial.print("    ptr: ");
        Serial.print((uint32_t) ptr);
        Serial.print(" byte: ");
        Serial.println((uint8_t) *ptr);
        ++ptr;
      }
    }
    if(m_pmqttClient->publish(m_mqttPublishTopic.c_str(), m_pcubeDataSend, numBytes))
    {
      m_cubeHasDataToRead = false;
      m_forceArchiveData = false;
      if (m_chattyCathy) Serial.println("successful!\n");
      setCommLEDPin(true);
      m_lastMqttPublishTime = nowTime;
    }
    else
    {
      if (m_chattyCathy) Serial.println("failed.");
    }
  }
  if (m_commLEDState)
  {
    if ((nowTime - m_lastMqttPublishTime) > m_mqttLedFlashMs) 
    {
      setCommLEDPin(false);
    }
  }
  delay(1);
  return;
}
void BlinkyPicoWMqtt::readWebPage()
{
  if (!m_webPageServed || m_webPageRead) return;

  WiFiClient client = m_wifiServer->accept();
  if (!client) return;

  const unsigned long requestTimeoutMs = 10000UL;
  const size_t maxHeaderBytes = 2048;
  const size_t maxBodyBytes = 2048;
  unsigned long requestStart = millis();

  // Read a byte, allowing for gaps between network packets.
  auto readByte = [&](char &out) -> bool
  {
    while (true)
    {
      rp2040.wdt_reset();

      if ((unsigned long)(millis() - m_apStartTime) >= AP_TIMEOUT_MS)
        return false;

      if ((unsigned long)(millis() - requestStart) >= requestTimeoutMs)
        return false;

      if (client.available())
      {
        int value = client.read();
        if (value >= 0)
        {
          out = (char)value;
          return true;
        }
      }
      else if (!client.connected())
      {
        return false;
      }

      delay(1);
    }
  };

  auto rejectRequest = [&]()
  {
    client.println("HTTP/1.1 400 Bad Request");
    client.println("Content-Type: text/plain");
    client.println("Connection: close");
    client.println();
    client.println("Invalid or incomplete request. Please try again.");
    client.stop();
  };

  // Read the complete HTTP headers.
  String header = "";
  bool headersComplete = false;
  char c;

  while (header.length() < maxHeaderBytes && readByte(c))
  {
    header += c;

    if (header.endsWith("\r\n\r\n"))
    {
      headersComplete = true;
      break;
    }
  }

  if (!headersComplete || !header.startsWith("POST /disconnected "))
  {
    rejectRequest();
    return;
  }

  // Locate Content-Length. HTTP header names are case-insensitive.
  String lowerHeader = header;
  lowerHeader.toLowerCase();

  int lengthStart = lowerHeader.indexOf("\r\ncontent-length:");
  if (lengthStart < 0)
  {
    rejectRequest();
    return;
  }

  lengthStart += 17; // Length of "\r\ncontent-length:"
  int lengthEnd = lowerHeader.indexOf("\r\n", lengthStart);

  if (lengthEnd < 0 ||
      lowerHeader.indexOf("\r\ncontent-length:", lengthEnd) >= 0)
  {
    rejectRequest();
    return;
  }

  String lengthText = lowerHeader.substring(lengthStart, lengthEnd);
  lengthText.trim();

  if (lengthText.length() == 0)
  {
    rejectRequest();
    return;
  }

  size_t contentLength = 0;

  for (size_t i = 0; i < lengthText.length(); ++i)
  {
    char digit = lengthText.charAt(i);

    if (digit < '0' || digit > '9')
    {
      rejectRequest();
      return;
    }

    // Check the limit before multiplying, avoiding integer overflow.
    unsigned int number = digit - '0';

    if (contentLength > (maxBodyBytes - number) / 10)
    {
      rejectRequest();
      return;
    }

    contentLength = contentLength * 10 + number;
  }

  if (contentLength == 0)
  {
    rejectRequest();
    return;
  }

  // Read exactly the number of body bytes declared by the browser.
  String data = "";

  while (data.length() < contentLength)
  {
    if (!readByte(c))
    {
      rejectRequest();
      return;
    }

    data += c;
  }

  // Decode application/x-www-form-urlencoded values.
  auto decodeValue = [](const String &encoded, String &decoded) -> bool
  {
    decoded = "";

    for (size_t i = 0; i < encoded.length(); ++i)
    {
      char ch = encoded.charAt(i);

      if (ch == '+')
      {
        decoded += ' ';
      }
      else if (ch == '%')
      {
        if (i + 2 >= encoded.length()) return false;

        auto hexValue = [](char h) -> int
        {
          if (h >= '0' && h <= '9') return h - '0';
          if (h >= 'A' && h <= 'F') return h - 'A' + 10;
          if (h >= 'a' && h <= 'f') return h - 'a' + 10;
          return -1;
        };

        int high = hexValue(encoded.charAt(i + 1));
        int low = hexValue(encoded.charAt(i + 2));

        if (high < 0 || low < 0) return false;

        char decodedChar = (char)((high << 4) | low);
        if (decodedChar == '\0') return false;

        decoded += decodedChar;
        i += 2;
      }
      else
      {
        decoded += ch;
      }
    }

    return true;
  };

  // Find a field by name. Reject duplicate instances of the field.
  auto getField = [&](const char *name, String &value) -> bool
  {
    bool found = false;
    int start = 0;

    while (start < (int)data.length())
    {
      int end = data.indexOf('&', start);
      if (end < 0) end = data.length();

      int equals = data.indexOf('=', start);

      if (equals >= start && equals < end &&
          data.substring(start, equals) == name)
      {
        if (found ||
            !decodeValue(data.substring(equals + 1, end), value))
        {
          return false;
        }

        found = true;
      }

      start = end + 1;
    }

    return found;
  };

  // Parse into temporary variables before changing any settings.
  String newSsid;
  String newWifiPassword;
  String newBox;

  String newServer;
  String newUsername;
  String newMqttPassword;
  String newTrayType;
  String newTrayName;

  bool valid =
    getField("ssid", newSsid) &&
    getField("pass", newWifiPassword) &&
    getField("bbox", newBox);

  if (m_cubeType == "cube")
  {
    valid = valid &&
      getField("serv", newServer) &&
      getField("unam", newUsername) &&
      getField("mpas", newMqttPassword) &&
      getField("tryt", newTrayType) &&
      getField("tryn", newTrayName);
  }
  else if (m_cubeType != "blinky-hub")
  {
    valid = false;
  }

  // These characters would interfere with the creds.json format.
  auto safeForFile = [](const String &value) -> bool
  {
    return value.indexOf('{') < 0 &&
           value.indexOf('}') < 0 &&
           value.indexOf('\r') < 0 &&
           value.indexOf('\n') < 0;
  };

  // Box, tray type, and tray name must each be one MQTT topic level.
  auto safeTopicLevel = [&](const String &value) -> bool
  {
    return value.length() > 0 &&
           safeForFile(value) &&
           value.indexOf('/') < 0 &&
           value.indexOf('+') < 0 &&
           value.indexOf('#') < 0;
  };

  valid = valid &&
    newSsid.length() > 0 &&
    safeForFile(newSsid) &&
    safeForFile(newWifiPassword) &&
    safeTopicLevel(newBox);

  if (m_cubeType == "cube")
  {
    valid = valid &&
      newServer.length() > 0 &&
      safeForFile(newServer) &&
      safeForFile(newUsername) &&
      safeForFile(newMqttPassword) &&
      safeTopicLevel(newTrayType) &&
      safeTopicLevel(newTrayName);
  }

  if (!valid)
  {
    rejectRequest();
    return;
  }

  // For a hub, preserve the factory-provisioned values.
  if (m_cubeType == "blinky-hub")
  {
    newServer = m_mqttServer;
    newUsername = m_mqttUsername;
    newMqttPassword = m_mqttPassword;
    newTrayType = m_trayType;
    newTrayName = m_trayName;
  }

  // Write a temporary file first, so an incomplete request or a failed
  // write does not immediately overwrite the existing credentials.
  const char *tempPath = "/creds.tmp";
  LittleFS.remove(tempPath);

  File file = LittleFS.open(tempPath, "w");
  if (!file)
  {
    client.println("HTTP/1.1 500 Internal Server Error");
    client.println("Content-Type: text/plain");
    client.println("Connection: close");
    client.println();
    client.println("Could not open temporary credentials file.");
    client.stop();
    return;
  }

  
  JsonDocument credentials;
  credentials["version"] = 1;
  credentials["device_serial"] = m_deviceSerial;
  credentials["device_type"] = m_cubeType;
  credentials["box"] = newBox;
  credentials["tray_type"] = newTrayType;
  credentials["tray_name"] = newTrayName;
  credentials["wifi"]["ssid"] = newSsid;
  credentials["wifi"]["password"] = newWifiPassword;
  credentials["mqtt"]["server"] = newServer;
  credentials["mqtt"]["username"] = newUsername;
  credentials["mqtt"]["password"] = newMqttPassword;

  size_t expectedBytes = measureJson(credentials);
  bool writeOK = !credentials.overflowed() &&
                 expectedBytes > 0 &&
                 serializeJson(credentials, file) == expectedBytes;

  file.flush();
  file.close();

  if (!writeOK)
  {
    LittleFS.remove(tempPath);
    client.println("HTTP/1.1 500 Internal Server Error");
    client.println("Content-Type: text/plain");
    client.println("Connection: close");
    client.println();
    client.println("Could not write credentials.");
    client.stop();
    return;
  }

  // Replace the existing credentials file with the completed file.
  if (!LittleFS.rename(tempPath, "/creds.json"))
  {
    LittleFS.remove(tempPath);
    client.println("HTTP/1.1 500 Internal Server Error");
    client.println("Content-Type: text/plain");
    client.println("Connection: close");
    client.println();
    client.println("Could not save credentials.");
    client.stop();
    return;
  }

  m_ssid = newSsid;
  m_wifiPassword = newWifiPassword;
  m_mqttServer = newServer;
  m_mqttUsername = newUsername;
  m_mqttPassword = newMqttPassword;
  m_box = newBox;
  m_trayType = newTrayType;
  m_trayName = newTrayName;

  m_mqttSubscribeTopic =
    m_box + "/" + m_cubeType + "/" + m_trayType + "/" +
    m_trayName + "/setting";

  m_mqttPublishTopic =
    m_box + "/" + m_cubeType + "/" + m_trayType + "/" +
    m_trayName + "/reading";

  if (m_chattyCathy)
  {
    Serial.println("Credentials saved. Rebooting.");
  }

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: text/html; charset=utf-8");
  client.println("Connection: close");
  client.println();
  client.println("<!DOCTYPE html>");
  client.println("<html><head><title>Blinky-Lite Credentials</title>");
  client.println("<style>");
  client.println("body{background-color:#083357;font-family:Arial;}");
  client.println("h1{color:white;font-size:300%;text-align:center;}");
  client.println("</style></head><body>");
  client.println("<h1>Blinky-Lite Credentials</h1><hr>");
  client.println("<h1>Accepted</h1>");
  client.println("</body></html>");

  m_webPageRead = true;
  rp2040.wdt_reset();
  delay(100);
  client.stop();

  m_wifiAccessPointMode = false;
  WiFi.disconnect();
  rp2040.reboot();
}

void BlinkyPicoWMqtt::serveWebPage()
{
  if (m_webPageServed) return;
  WiFiClient client = m_wifiServer->accept();

  if (client) 
  {
    if (m_chattyCathy)
    {
      Serial.println("    new client. Serving webpage.");
      Serial.println("");
    }
    String header = "";
    while (client.connected() && !m_webPageServed) 
    {
      rp2040.wdt_reset();;
      if (client.available()) 
      {
        char c = client.read();
        header.concat(c);
      }
      else
      {
        break;
      }
    }
//    if (m_chattyCathy) Serial.print("    Returned header: ");
//    if (m_chattyCathy) Serial.println(header);
    if (header.indexOf("Upgrade-Insecure-Requests: 1") < 0) return;

    const char* pagePath = nullptr;

    if (m_cubeType == "blinky-hub")
      pagePath = "/setup-hub.html";
    else if (m_cubeType == "cube")
      pagePath = "/setup.html";
    else
    {
      client.stop();
      return;
    }

    File page = LittleFS.open(pagePath, "r");

    if (page)
    {
      // Escape values before placing them inside HTML attributes.
      auto escapeAttribute = [](String value) -> String {
        value.replace("&", "&amp;");
        value.replace("\"", "&quot;");
        value.replace("<", "&lt;");
        value.replace(">", "&gt;");
        value.replace("'", "&#39;");
        return value;
      };

      client.println("HTTP/1.1 200 OK");
      client.println("Content-Type: text/html; charset=utf-8");
      client.println("Connection: close");
      client.println();

      while (page.available())
      {
        String line = page.readStringUntil('\n');

        // The supplied template has at most one placeholder per line.
        if (line.indexOf("{{SSID}}") >= 0)
          line.replace("{{SSID}}", escapeAttribute(m_ssid));
        else if (line.indexOf("{{PASS}}") >= 0)
          line.replace("{{PASS}}", escapeAttribute(m_wifiPassword));
        else if (line.indexOf("{{SERV}}") >= 0)
          line.replace("{{SERV}}", escapeAttribute(m_mqttServer));
        else if (line.indexOf("{{UNAM}}") >= 0)
          line.replace("{{UNAM}}", escapeAttribute(m_mqttUsername));
        else if (line.indexOf("{{MPAS}}") >= 0)
          line.replace("{{MPAS}}", escapeAttribute(m_mqttPassword));
        else if (line.indexOf("{{BBOX}}") >= 0)
          line.replace("{{BBOX}}", escapeAttribute(m_box));
        else if (line.indexOf("{{TRYT}}") >= 0)
          line.replace("{{TRYT}}", escapeAttribute(m_trayType));
        else if (line.indexOf("{{TRYN}}") >= 0)
          line.replace("{{TRYN}}", escapeAttribute(m_trayName));
        else if (line.indexOf("{{CUBE_UNKNOWN}}") >= 0)
          line.replace("{{CUBE_UNKNOWN}}",
                      (m_cubeType != "cube" && m_cubeType != "blinky-hub")
                        ? "selected" : "");
        else if (line.indexOf("{{CUBE_CUBE}}") >= 0)
          line.replace("{{CUBE_CUBE}}",
                      m_cubeType == "cube" ? "selected" : "");
        else if (line.indexOf("{{CUBE_HUB}}") >= 0)
          line.replace("{{CUBE_HUB}}",
                      m_cubeType == "blinky-hub" ? "selected" : "");
        client.println(line);
      }

      page.close();
      m_webPageRead = false;
      m_webPageServed = true;
      rp2040.wdt_reset();
      delay(100);
      client.stop();
      return;
    }
  }
}
String BlinkyPicoWMqtt::replaceHtmlEscapeChar(String inString)
{
  String outString = "";
  char hexBuff[3];
  char *hexptr;
  for (int ii = 0; ii < inString.length(); ++ii)
  {
    char testChar = inString.charAt(ii);
    if (testChar == '%')
    {
      inString.substring(ii + 1,ii + 3).toCharArray(hexBuff, 3);
      char specialChar = (char) strtoul(hexBuff, &hexptr, 16);
      outString += specialChar;
      ii = ii + 2;
    }
    else
    {
      outString += testChar;
    }
  }
  return outString;
}
boolean BlinkyPicoWMqtt::publishCubeData(uint8_t* pcubeSetting, uint8_t* pcubeReading, boolean forceArchiveData)
{
  if (!m_mqttConnected) return false;
  if (m_cubeHasDataToRead) return false;
  if (m_pcubeDataSend == nullptr) return false;

  uint8_t* memPtr = m_pcubeDataSend + m_sizeofMqttDataHeader;
  uint8_t* datPtr = pcubeSetting;
  for (int ii = 0; ii < m_sizeofCubeSetting; ++ii)
  {
    *memPtr = *datPtr;
    ++memPtr;
    ++datPtr;
  }
  datPtr = pcubeReading;
  for (int ii = 0; ii < m_sizeofCubeReading; ++ii)
  {
    *memPtr = *datPtr;
    ++memPtr;
    ++datPtr;
  }

  m_forceArchiveData = forceArchiveData;
  m_cubeHasDataToRead = true;
  return true;
}
void BlinkyPicoWMqtt::subscribeCubeData(char* topic, byte* payload, unsigned int length) 
{
  if (m_mqttHasDataToRead) return;
  unsigned int dataLength = m_sizeofMqttDataHeader + m_sizeofCubeSetting + 2 * m_sizeofCubeReading;
  if (dataLength != length) return;
  uint8_t* memPtr = m_pcubeDataRecv;
  uint8_t* datPtr = (uint8_t*) payload;
  if (m_chattyCathy) 
  {
    Serial.println("");
    Serial.println("Receiving MQTT data....");
  }
  for (int ii = 0; ii < dataLength; ++ii)
  {
    if (m_chattyCathy) 
    {
        Serial.print("    ptr: ");
        Serial.print((uint32_t) memPtr);
        Serial.print(" byte: ");
        Serial.println((uint8_t) *datPtr);
    }
    *memPtr = *datPtr;
    ++memPtr;
    ++datPtr;
  }
  if (m_chattyCathy) Serial.println("");
  m_mqttHasDataToRead = true;
  return;  
}
boolean BlinkyPicoWMqtt::retrieveCubeSetting(uint8_t* pcubeSetting)
{
  if (!m_mqttConnected) return false;
  if (!m_mqttHasDataToRead) return false;
  uint8_t* memPtr = m_pcubeDataRecv + m_sizeofMqttDataHeader;
  uint8_t* datPtr = pcubeSetting;
  for (int ii = 0; ii < m_sizeofCubeSetting; ++ii)
  {
    *datPtr = *memPtr;
    ++memPtr;
    ++datPtr;
  }
  m_mqttHasDataToRead = false;
  m_initSettings = false;
  return true;
}
boolean BlinkyPicoWMqtt::retrieveCubeSetting(uint8_t* pcubeSetting, uint8_t* pcubeReadingLow, uint8_t* pcubeReadingHigh)
{
  if (!m_mqttConnected) return false;
  if (!m_mqttHasDataToRead) return false;
  uint8_t* memPtr = m_pcubeDataRecv + m_sizeofMqttDataHeader;
  uint8_t* datPtr = pcubeSetting;
  for (int ii = 0; ii < m_sizeofCubeSetting; ++ii)
  {
    *datPtr = *memPtr;
    ++memPtr;
    ++datPtr;
  }
  datPtr = pcubeReadingLow;
  for (int ii = 0; ii < m_sizeofCubeReading; ++ii)
  {
    *datPtr = *memPtr;
    ++memPtr;
    ++datPtr;
  }
  datPtr = pcubeReadingHigh;
  for (int ii = 0; ii < m_sizeofCubeReading; ++ii)
  {
    *datPtr = *memPtr;
    ++memPtr;
    ++datPtr;
  }
  m_mqttHasDataToRead = false;
  m_initSettings = false;
  return true;
}
boolean BlinkyPicoWMqtt::isInitialized()
{
    return !m_initSettings;
}