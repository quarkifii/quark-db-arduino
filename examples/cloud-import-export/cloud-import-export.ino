// Cloud driven import/export of the database over HTTPS.
//
// The server sends a command on the MQTT "in" topic:
//   {"__quarkdb__msg__":true,"type":"pushImport","taskId":"t42",
//    "url":"https://files.example.com/db.dm","user":"u","pass":"p"}
//       the device downloads the archive (exportAll format) in chunks with
//       HTTP Range requests and imports it. Add "lists":["config","log"] to
//       add/replace only those lists and keep every other one.
//   {"__quarkdb__msg__":true,"type":"pushExport","taskId":"t43",
//    "url":"https://files.example.com/upload","user":"u","pass":"p"}
//       the device exports every list (or only "lists") into an archive and
//       uploads it in chunks, one POST per chunk with a Content-Range header.
//
// The device answers on the "out" topic with one "task" message per stage:
//   init -> progress (after every chunk) -> done | error
// "done" or "error" ends the task; the server may then send the next one.
// See API.md ("Cloud import/export tasks") for every field and error code.
//
// Needs the PubSubClient library (https://github.com/knolleary/pubsubclient).
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#else
#include <WiFi.h>
#endif
#include <PubSubClient.h>
#include <QuarkDB.h>
#include <QuarkMqttTransport.h>
#include <QuarkEspHttpClient.h>

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASS = "your-password";
const char* MQTT_HOST = "broker.example.com";
const int MQTT_PORT = 1883;
const char* DEVICE_ID = "esp-device-1";

QuarkDB quarkDB;
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
QuarkMqttTransport transport(mqtt);
QuarkSyncConfig syncConfig;
// HTTPS client for the tasks. The server certificate is NOT verified unless
// a root CA is given with http.setCACert(...) in setup().
QuarkEspHttpClient http;

unsigned long lastReconnectAttempt = 0;

void onMqttMessage(char* topic, uint8_t* payload, unsigned int length) {
  if (quarkDB.isQuarkDBMessage(topic, payload, length) && quarkDB.handleMessage(topic, payload, length)) {
    return;  // pushImport / pushExport only start the task here
  }
  Serial.printf("Other message on %s\n", topic);
}

bool connectMqtt() {
  if (!mqtt.connect(DEVICE_ID)) {
    return false;
  }
  Serial.println("MQTT connected");
  quarkDB.syncCloud();  // subscribes to the "in" topic
  return true;
}

void setup() {
  Serial.begin(115200);
  while (!quarkDB.init(QUARKDB_SPIFFS_FILE_TYPE)) {
    delay(100);
  }
  if (quarkDB.getRecordCount("config") < 0) {
    quarkDB.createList("config");
    JsonDocument doc;
    doc["key"] = "interval";
    doc["value"] = 60;
    quarkDB.addRecord("config", doc.as<JsonObject>());
  }

  syncConfig.publishTopic = String("devices/") + DEVICE_ID + "/quarkdb/out";
  syncConfig.subscribeTopic = String("devices/") + DEVICE_ID + "/quarkdb/in";
  syncConfig.deviceId = DEVICE_ID;
  syncConfig.taskChunkBytes = 2048;      // bytes per HTTP request
  syncConfig.taskMaxBytes = 128 * 1024;  // largest archive pushImport accepts
  syncConfig.taskRetries = 3;            // per chunk
  syncConfig.taskTimeoutMs = 10UL * 60UL * 1000UL;
  // Only accept task URLs on your own server
  syncConfig.taskUrlPrefix = "https://files.example.com/";

  mqtt.setBufferSize(syncConfig.maxPayloadBytes + syncConfig.publishTopic.length() + 16);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);

  // http.setCACert(ROOT_CA_PEM);  // verify the server certificate
  http.setTimeout(15000);

  quarkDB.enableSync(&transport, syncConfig);
  quarkDB.enableCloudTasks(&http);

  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

void loop() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!mqtt.connected()) {
      if (millis() - lastReconnectAttempt > 5000) {
        lastReconnectAttempt = millis();
        connectMqtt();
      }
    } else {
      mqtt.loop();
      // One HTTP chunk per call; keeps the MQTT connection serviced in between
      if (quarkDB.processCloudTask()) {
        JsonDocument info;
        quarkDB.getCloudTaskInfo(&info);
        Serial.printf("task %s: %s %lu/%ld\n", info["taskId"].as<const char*>(), info["step"].as<const char*>(),
                      info["bytes"].as<unsigned long>(), info["total"].as<long>());
      }
      quarkDB.reportStatus();
    }
  }
}
