/*
 * IntelliTank firmware (ESP32-WROOM-32E, Arduino framework)
 *
 * Smart aquarium controller: monitors temperature, ammonia, food level and
 * water level, runs automatic water changes (pump out -> dechlorinator dose ->
 * solenoid refill) and talks to the Blynk mobile app over Wi-Fi.
 *
 * Wi-Fi and Blynk credentials live in secrets.h (git-ignored).
 * Copy secrets.example.h to secrets.h and fill in your own values.
 *
 * Author: Nicholas Wind
 */

#include "secrets.h"  // BLYNK_TEMPLATE_ID, BLYNK_TEMPLATE_NAME, BLYNK_AUTH_TOKEN, WIFI_SSID, WIFI_PASS

#include <WiFi.h>
#include <WiFiClient.h>
#include <BlynkSimpleEsp32.h>
#include <ESP32Servo.h>
#include <OneWire.h>
#include <DallasTemperature.h>


// WiFi credentials
char ssid[] = WIFI_SSID;
char pass[] = WIFI_PASS;


// Define GPIO pins
#define LED_PIN 2
#define SERVO_PIN 13
#define TRIG_PIN 32
#define ECHO_feeder 22
#define ECHO_waterchange 33
#define SOLENOID_PIN 17
#define MOTOR_PIN 21
#define INITIAL_WL 18
#define TEMP_2 23
#define AMMONIA 35
#define DECHLOR 14


#define TEMPERATURE_PRECISION 9
#define MAX_AMMONIA 20


OneWire oneWire(TEMP_2);

// Pass our oneWire reference to Dallas Temperature.
DallasTemperature sensors(&oneWire);

int numberOfDevices; // Number of temperature devices found

DeviceAddress tempDeviceAddress;

// Create a Servo object
Servo myservo;


// Ultrasonic sensor parameters
const float SPEED_OF_SOUND_AIR = 34300.0; // in cm/s
const float SPEED_OF_SOUND_WATER = 148200.0; // in cm/s
const long FULL_DISTANCE_US = 0;
const long EMPTY_DISTANCE_US = 350;
const long MAX_DISTANCE_US = 400;
const long MIN_DISTANCE_US = 58;
const long DISTANCE_DIFF_CM = 4; // water change height
const long MAX_TEMP = 29;


BlynkTimer timer;
bool waterChange = false;
bool motorState = false;
unsigned long motorTimer = 0;


// Function to be called when Button on V0 is pressed
BLYNK_WRITE(V0){
  int pinValue = param.asInt(); // Get the value from the app
  digitalWrite(LED_PIN, pinValue); // Set GPIO2 accordingly
  Serial.print("LED on V0: ");
  Serial.println(pinValue ? "ON" : "OFF");
}


// Function to be called when Button on V1 is pressed: run the fish feeder
BLYNK_WRITE(V1){
  int pinValue = param.asInt(); // Get the value from the app
  if (pinValue == 1) { // Button pressed
    myservo.attach(SERVO_PIN); // Attach the servo

    // Move the servo to 180 degrees gradually
    for (int angle = 0; angle <= 180; angle++) {
      myservo.write(angle);
      delay(15); // Adjust the delay for speed control
    }
    delay(1000); // Pause for 1 second

    // Move the servo back to 0 degrees gradually
    for (int angle = 180; angle >= 0; angle--) {
      myservo.write(angle);
      delay(15); // Adjust the delay for speed control
    }
    delay(1000); // Pause for 1 second

    myservo.detach(); // Detach the servo to stop the humming noise
  }
}


// Function to measure the food level and send it to Blynk
void measureFoodLevel(){
  long duration, percentage;

  // Send a 10us pulse to trigger
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // Read the echo pin
  duration = pulseIn(ECHO_feeder, HIGH);

  // Check for minimum distance threshold
  if (duration < MIN_DISTANCE_US) {
    duration = 0; // Treat as full if below minimum threshold
  }

  // Determine the status based on the duration
  if (duration > MAX_DISTANCE_US) {
    percentage = 0; // Open
  } else if (duration <= FULL_DISTANCE_US) {
    percentage = 100; // Full
  } else if (duration > FULL_DISTANCE_US && duration <= EMPTY_DISTANCE_US) {
    // Calculate the percentage between full and empty (inverted)
    percentage = map(duration, FULL_DISTANCE_US, EMPTY_DISTANCE_US, 100, 1);
  } else {
    percentage = 0; // Empty
  }

  // Send the percentage to the Blynk gauge
  Blynk.virtualWrite(V2, percentage);
}


// Function to measure the water level using the ultrasonic sensor
float measureWaterLevel(){
  long duration = 0;
  float distance = 0;

  // Send a 10us pulse to trigger
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // Read the echo pin
  duration = pulseIn(ECHO_waterchange, HIGH);

  // Calculate the distance (cm) from the round-trip time
  distance = duration * 343/20000;
  return distance;
}


// Water change cycle: pump out -> dose dechlorinator -> refill through solenoid
void controlPumpAndSolenoid() {
  // Empty the tank by the set height, pulsing the pump (~55% duty, ~111 Hz)
  while(INITIAL_WL + DISTANCE_DIFF_CM >= measureWaterLevel() && waterChange == true){
    digitalWrite(MOTOR_PIN,HIGH);
    delay(5);
    digitalWrite(MOTOR_PIN,LOW);
    delay(4);
    Serial.println("m");
  }
  digitalWrite(MOTOR_PIN,LOW);

  if (waterChange == true) {
    myservo.attach(DECHLOR); // Attach the dechlorinator servo

    // Open the dechlorinator valve
    for (int angle = 0; angle <= 10; angle++) {
      myservo.write(angle);
      delay(15); // Adjust the delay for speed control
    }
    delay(1000); // Pause for 1 second

    // Close it again
    for (int angle = 10; angle >= 0; angle--) {
      myservo.write(angle);
      delay(15); // Adjust the delay for speed control
    }
    delay(1000); // Pause for 1 second

    for (int angle = 0; angle <= 10; angle++) {
      myservo.write(angle);
      delay(15); // Adjust the delay for speed control
    }

    myservo.detach(); // Detach the servo to stop the humming noise
  }

  digitalWrite(MOTOR_PIN,LOW);
  digitalWrite(SOLENOID_PIN,LOW);
  Serial.println("Water has been emptied");

  // Refill through the solenoid valve until the original level is reached
  while(measureWaterLevel() >= INITIAL_WL && waterChange == true){
    digitalWrite(SOLENOID_PIN,HIGH);
    Serial.println("s");
  }
  waterChange = false;
}


// Read the tank temperature, report it to Blynk, trigger a cooling water change if too hot
void sendTemperature() {
  sensors.requestTemperatures(); // Send the command to get temperatures
  float temperatureC = sensors.getTempCByIndex(0); // Read temperature in Celsius
  // Send the temperature to Blynk
  Blynk.virtualWrite(V4, temperatureC);
  Serial.print("Temperature: ");
  Serial.println(temperatureC);
  if (temperatureC > 27&& temperatureC < 84) {
    waterChange = true;
  }
}


// Read the ammonia sensor ADC value and trigger a water change above the threshold
void readAmmonia() {
  int ammoniaLevel = 0;
  ammoniaLevel = analogRead(AMMONIA);
  Serial.print("Ammonia level is: ");
  Serial.println(ammoniaLevel);
  if (ammoniaLevel > MAX_AMMONIA) {
    waterChange = true;
  }
}


// Function to be called when Button on V3 is pressed: manual water change
BLYNK_WRITE(V3){
  int pinValue = param.asInt(); // Get the value from the app
  if (pinValue == 1) { // Button pressed
    waterChange = true; // Start the process
  }
}


void printAddress(DeviceAddress deviceAddress)
{
  for (uint8_t i = 0; i < 8; i++)
  {
    if (deviceAddress[i] < 16) Serial.print("0");
    Serial.print(deviceAddress[i], HEX);
  }
}


void setup(){
  pinMode(LED_PIN, OUTPUT); // Set GPIO2 as an output
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_feeder, INPUT);
  pinMode(ECHO_waterchange, INPUT);
  pinMode(SOLENOID_PIN, OUTPUT);
  pinMode(MOTOR_PIN, OUTPUT);
  pinMode(AMMONIA, INPUT);
  pinMode(DECHLOR, OUTPUT);

  digitalWrite(SOLENOID_PIN, LOW); // Ensure solenoid is closed initially
  digitalWrite(MOTOR_PIN, LOW); // Ensure motor is stopped initially

  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass, "blynk.cloud", 8080);

  // Set up a timer to measure the food level every second
  timer.setInterval(1000L, measureFoodLevel);

  // Set up a timer to control the pump and solenoid
  timer.setInterval(100L, controlPumpAndSolenoid);

  timer.setInterval(5000L, sendTemperature);

  timer.setInterval(2000L, readAmmonia);

  Serial.begin(115200);

  Serial.println("Dallas Temperature IC Control Library Demo");

  // Start up the library
  sensors.begin();
  // Grab a count of devices on the wire
  numberOfDevices = sensors.getDeviceCount();
  // locate devices on the bus
  Serial.print("Locating devices...");
  Serial.print("Found ");
  Serial.print(numberOfDevices, DEC);
  Serial.println(" devices.");

  // report parasite power requirements
  Serial.print("Parasite power is: ");
  if (sensors.isParasitePowerMode()) Serial.println("ON");
  else Serial.println("OFF");

  // Loop through each device, print out address
  for(int i=0;i<numberOfDevices; i++)
  {
    // Search the wire for address
    if(sensors.getAddress(tempDeviceAddress, i))
    {
      Serial.print("Found device ");
      Serial.print(i, DEC);
      Serial.print(" with address: ");
      printAddress(tempDeviceAddress);
      Serial.println();
      Serial.print("Setting resolution to ");
      Serial.println(TEMPERATURE_PRECISION, DEC);
      // set the resolution to TEMPERATURE_PRECISION bit
      sensors.setResolution(tempDeviceAddress, TEMPERATURE_PRECISION);
      Serial.print("Resolution actually set to: ");
      Serial.print(sensors.getResolution(tempDeviceAddress), DEC);
      Serial.println();
    }else{
      Serial.print("Found ghost device at ");
      Serial.print(i, DEC);
      Serial.print(" but could not detect address. Check power and cabling");
    }
  }

  delay(3000);
}


void loop(){
  Blynk.run();
  timer.run();
  delay(60);
}
