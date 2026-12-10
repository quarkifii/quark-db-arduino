#include <QuarkDB.h>

// Aggregate functions: MAX, MIN, SUM, AVG and COUNT of one element over the
// records matching a selector.
//
//   double getAggregate(listName, selector, element, aggregateType);
//   int    getAggregate(listName, selector, element, aggregateType, double* result);
//
// Constraints
//  * element is a simple json path: "age", "address.city", "scores[0]", "a[0].b[5].c.f"
//    or "scores.0"; at most 64 characters (__QUARKDB_MAX_PATH_LEN__)
//  * records where the element is missing (or null) are skipped; MAX, MIN, SUM
//    and AVG also skip elements that are not numbers, COUNT takes any value
//  * values are rounded to two decimals, so compare them with a tolerance
//  * the value form returns -1 on error and when MAX, MIN or AVG have nothing
//    to aggregate (SUM and COUNT of nothing are 0); the double* form returns
//    how many records contributed instead, so 0 and -1 are distinguishable
//  * the heap is checked before each record is parsed: a list too big for the
//    free memory gives -1 and an "ERROR: Not enough free memory ..." line on
//    Serial instead of a reboot
// See aggregate-data-groupby for the same aggregates grouped by an element.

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
  //Sample data: name, age, temperature and city, plus a few scores in an array
  String nameArray[5] = {"test-0" , "test-1", "test-2", "test-3", "test-4"};
  int ageArray[5] = {30, 43, 46, 24, 36};
  float tempArray[5] = {23.4f , 24.8f, 25.8f, 26.1f, 25.9f};
  String cityArray[5] = {"BLR", "DEL", "BLR", "MUM", "DEL"};

  for(int i = 0 ; i < 5; i++) {
    JsonDocument doc;
    doc["name"] = nameArray[i];
    doc["age"] = ageArray[i];
    doc["temp"] = tempArray[i];
    doc["address"]["city"] = cityArray[i];
    JsonArray scores = doc["scores"].to<JsonArray>();
    scores.add(i * 10);
    scores.add(i * 10 + 5);
    if(!quarkDB.addRecord("testList", doc.as<JsonObject>())) {
      Serial.printf("ERROR:Failed To add %d\n", (i + 1));
    }
  }
  // One record without age or temp: it is skipped by the aggregates below
  JsonDocument partial;
  partial["name"] = "test-5";
  partial["address"]["city"] = "BLR";
  quarkDB.addRecord("testList", partial.as<JsonObject>());

  // Aggregates over every record (the record without age does not count)
  check("MAX age", quarkDB.getAggregate("testList", "{}", "age", MAX), 46);
  check("MIN age", quarkDB.getAggregate("testList", "{}", "age", MIN), 24);
  check("SUM age", quarkDB.getAggregate("testList", "{}", "age", SUM), 179);
  check("AVG age", quarkDB.getAggregate("testList", "{}", "age", AVG), 35.8);
  check("COUNT age", quarkDB.getAggregate("testList", "{}", "age", COUNT), 5);
  check("COUNT name", quarkDB.getAggregate("testList", "{}", "name", COUNT), 6);   // strings count too

  // Floating point data: two decimals
  check("MAX temp", quarkDB.getAggregate("testList", "{}", "temp", MAX), 26.1);
  check("AVG temp", quarkDB.getAggregate("testList", "{}", "temp", AVG), 25.2);

  // Aggregates over a selection, with nested and array elements
  check("MAX age where age > 30", quarkDB.getAggregate("testList", "{\"age\" : { \"$gt\" : 30 } }", "age", MAX), 46);
  check("AVG age where age > 30", quarkDB.getAggregate("testList", "{\"age\" : { \"$gt\" : 30 } }", "age", AVG), 41.67);
  check("COUNT in BLR", quarkDB.getAggregate("testList", "{\"address.city\" : \"BLR\"}", "name", COUNT), 3);
  check("SUM scores[1]", quarkDB.getAggregate("testList", "{}", "scores[1]", SUM), 125);
  check("MAX scores.0", quarkDB.getAggregate("testList", "{}", "scores.0", MAX), 40);

  // The other overload also tells how many records contributed
  double avgTemp = 0;
  int contributed = quarkDB.getAggregate("testList", "{}", "temp", AVG, &avgTemp);
  Serial.printf("AVG temp = %.2f over %d records\n", avgTemp, contributed);   // 25.20 over 5 records

  // MAX of nothing has no value: -1. SUM and COUNT of nothing are 0.
  check("MAX age where age > 100", quarkDB.getAggregate("testList", "{\"age\" : { \"$gt\" : 100 } }", "age", MAX), -1);
  check("COUNT age where age > 100", quarkDB.getAggregate("testList", "{\"age\" : { \"$gt\" : 100 } }", "age", COUNT), 0);
  // With the double* form, 0 contributing records tells the two apart
  double value = 0;
  contributed = quarkDB.getAggregate("testList", "{\"age\" : { \"$gt\" : 100 } }", "age", MAX, &value);
  Serial.printf("MAX age where age > 100: %d records contributed\n", contributed);   // 0

  // Errors: -1 and a message on Serial
  check("unknown type", quarkDB.getAggregate("testList", "{}", "age", 9), -1);
  check("path over 64 characters", quarkDB.getAggregate("testList", "{}",
        "a.very.very.very.very.very.very.very.very.very.very.very.long.path.x", MAX), -1);
  check("missing list", quarkDB.getAggregate("noList", "{}", "age", MAX), -1);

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
