#include <QuarkDB.h>

// Aggregate functions grouped by an element: MAX, MIN, SUM, AVG or COUNT of
// one element computed separately for each distinct value of another element,
// like SQL GROUP BY.
//
//   int getAggregateByGroup(listName, selector, aggregateElement, groupByElement,
//                           aggregateType, JsonDocument* results);
//
// results becomes an object with one member per group, {"BLR":46,"DEL":43},
// in the order the groups are first seen; the return value is the number of
// groups, -1 on error (results is then an empty object).
//
// Constraints
//  * both elements are simple json paths ("age", "address.city", "scores[0]")
//    of at most 64 characters (__QUARKDB_MAX_PATH_LEN__)
//  * the group by element must be a string, number or boolean; records where
//    it is missing, an object or an array are skipped. Numbers and booleans
//    become keys as their json text: results["30"], results["true"]
//  * records where the aggregate element is missing, or not a number for
//    MAX/MIN/SUM/AVG, are skipped; a group only exists if a record contributed
//  * values are rounded to two decimals and stored as integers when whole
//  * each group costs a little heap: the heap is checked before creating one
//    and the call gives -1 with "ERROR: Not enough free memory for more
//    aggregate groups (N so far)" on Serial rather than rebooting the board.
//    Narrow the selector or group by an element with fewer distinct values
// See aggregate-data for the plain aggregates.

QuarkDB quarkDB;

void setup() {
  Serial.begin(115200);
  bool status = false;
  short timeout = 0;
  //Wait for max 30 secs init
  while(!status && (++timeout) < 3000) {
    status = quarkDB.init(QUARKDB_SPIFFS_FILE_TYPE);
    delay(10);
  }
  if(status) {
    Serial.println("QuarkDB initialized");
  }
}

// Aggregate values are rounded to two decimals, so compare to two decimals
void check(const char* what, double got, double expected) {
  if(fabs(got - expected) < 0.01) {
    Serial.printf("%s = %.2f OK\n", what, got);
  }else {
    Serial.printf("ERROR: %s = %.2f, expected %.2f\n", what, got, expected);
  }
}

void loop() {
  Serial.println("Creating List..");
  if(quarkDB.createList("testList")) {
    Serial.println("Successfully added List");
  }else {
    Serial.println("Failed To add");
  }
  //Sample data: name, age, temperature, active flag and city, plus scores in an array
  String nameArray[5] = {"test-0" , "test-1", "test-2", "test-3", "test-4"};
  int ageArray[5] = {30, 43, 46, 24, 36};
  float tempArray[5] = {23.4f , 24.8f, 25.8f, 26.1f, 25.9f};
  bool activeArray[5] = {true, false, true, false, true};
  String cityArray[5] = {"BLR", "DEL", "BLR", "MUM", "DEL"};

  for(int i = 0 ; i < 5; i++) {
    JsonDocument doc;
    doc["name"] = nameArray[i];
    doc["age"] = ageArray[i];
    doc["temp"] = tempArray[i];
    doc["active"] = activeArray[i];
    doc["address"]["city"] = cityArray[i];
    JsonArray scores = doc["scores"].to<JsonArray>();
    scores.add(i % 2 == 0 ? 10 : 20);
    if(!quarkDB.addRecord("testList", doc.as<JsonObject>())) {
      Serial.printf("ERROR:Failed To add %d\n", (i + 1));
    }
  }
  // A record without a city: skipped when grouping by address.city
  JsonDocument noCity;
  noCity["name"] = "test-5";
  noCity["age"] = 99;
  quarkDB.addRecord("testList", noCity.as<JsonObject>());

  JsonDocument results;

  // Largest age per city. The record without a city is not in any group.
  int groups = quarkDB.getAggregateByGroup("testList", "{}", "age", "address.city", MAX, &results);
  Serial.printf("%d groups: ", groups);      // 3 groups
  serializeJson(results, Serial);            // {"BLR":46,"DEL":43,"MUM":24}
  Serial.println();
  check("MAX age in BLR", results["BLR"].as<double>(), 46);
  check("MAX age in DEL", results["DEL"].as<double>(), 43);
  check("MAX age in MUM", results["MUM"].as<double>(), 24);

  // Every group value is available by its key; iterate for a report
  quarkDB.getAggregateByGroup("testList", "{}", "name", "address.city", COUNT, &results);
  for (JsonPair group : results.as<JsonObject>()) {
    Serial.printf("%s has %d people\n", group.key().c_str(), group.value().as<int>());
  }

  // Average temperature per city: two decimals
  quarkDB.getAggregateByGroup("testList", "{}", "temp", "address.city", AVG, &results);
  serializeJson(results, Serial);            // {"BLR":24.6,"DEL":25.35,"MUM":26.1}
  Serial.println();
  check("AVG temp in DEL", results["DEL"].as<double>(), 25.35);

  // With a selector: only the active people
  groups = quarkDB.getAggregateByGroup("testList", "{\"active\" : true}", "age", "address.city", SUM, &results);
  Serial.printf("%d groups among active people: ", groups);   // 2 groups, MUM has no active person
  serializeJson(results, Serial);            // {"BLR":76,"DEL":36}
  Serial.println();

  // Group by a boolean or a number: the key is the value's json text
  quarkDB.getAggregateByGroup("testList", "{}", "age", "active", AVG, &results);
  serializeJson(results, Serial);            // {"true":37.33,"false":33.5}
  Serial.println();
  check("AVG age of active", results["true"].as<double>(), 37.33);
  quarkDB.getAggregateByGroup("testList", "{}", "age", "scores[0]", COUNT, &results);
  serializeJson(results, Serial);            // {"10":3,"20":2}
  Serial.println();
  check("COUNT with first score 10", results["10"].as<double>(), 3);

  // No group at all: 0 and an empty object
  groups = quarkDB.getAggregateByGroup("testList", "{\"age\" : {\"$gt\" : 200}}", "age", "address.city", MAX, &results);
  Serial.printf("%d groups, results: ", groups);   // 0 groups, results: {}
  serializeJson(results, Serial);
  Serial.println();

  // Errors: -1, an empty object and a message on Serial
  check("group by path over 64 characters", quarkDB.getAggregateByGroup("testList", "{}", "age",
        "a.very.very.very.very.very.very.very.very.very.very.very.long.path.x", MAX, &results), -1);
  check("missing list", quarkDB.getAggregateByGroup("noList", "{}", "age", "address.city", MAX, &results), -1);

  Serial.println("Deleting list now");
  if(quarkDB.deleteList("testList")) {
    Serial.println("Successfully deleted List");
  }else {
    Serial.println("Failed To delete");
  }
  delay(3000);

  // Uncomment below to process command line interface
  //quarkDB.processSerialCommand();
}
