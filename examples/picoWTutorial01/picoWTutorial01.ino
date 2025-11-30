int ledRead;
int ledWrite;

void setup() 
{
  Serial.begin(115200);
  pinMode(12, OUTPUT);
  analogWrite(12, 0);
  ledWrite = 0;
  ledRead = 0;
  analogWrite(12, ledWrite);
}

void loop() 
{
  analogWrite(12, ledWrite);
  delay(50);
  ledRead = analogRead(A0);
  Serial.print("ledWrite:");
  Serial.print(ledWrite);
  Serial.print(",");
  Serial.print("ledRead:");
  Serial.println(ledRead);
  ledWrite = ledWrite + 1;
  if (ledWrite > 255) ledWrite = 0;
  delay(50);
}
