/**************************************************************************/
/*!
@file     safeCracker.ino
@author   Stuart Feichtinger
@license  MIT (see license.txt)
Main program running an automatic laser-turret cat toy using a pan-tilt
rig (https://www.adafruit.com/products/1967) and laser diode
(https://www.adafruit.com/products/1054). Random laser path, speed
and pauses determined by homebrew Markov chain algorithm.
@section  HISTORY
v1.0.0 - First release

/**************************************************************************/

#include <TMCStepper.h>
#include <Arduino.h>
#include "dial.h"
using namespace TMC2130_n;


#define STALL_VALUE 40 // [-64..63]


#define EN_PIN           10 // Enable
#define DIR_PIN          5 // Direction
#define STEP_PIN         6 // Step
#define CS_PIN           9 // Chip select

//#define SW_MOSI          66 // Software Master Out Slave In (MOSI)
//#define SW_MISO          44 // Software Master In Slave Out (MISO)
//#define SW_SCK           64 // Software Slave Clock (SCK)
//#define SW_RX            63 // TMC2208/TMC2224 SoftwareSerial receive pin
//#define SW_TX            40 // TMC2208/TMC2224 SoftwareSerial transmit pin
//#define SERIAL_PORT Serial1 // TMC2208/TMC2224 HardwareSerial port
//#define DRIVER_ADDRESS 0b00 // TMC2209 Driver address according to MS1 and MS2

volatile uint32_t counter = 0;
volatile bool intFlag = false;
#define STEPS_PER_REV 200
#define MICROSTEPS 1
#define MS_PER_REV (STEPS_PER_REV * MICROSTEPS)
#define STEPPER_RPS 1 
#define MS_DELAY (1000000 / (MS_PER_REV * STEPPER_RPS))

int period = MS_DELAY;
const int dutyCycle = 50; // Duty cycle as a percentage (0-100)

volatile bool pulseState = false; // Global variable to track pulse state

#define R_SENSE 0.1f // Match to your driver
                      // SilentStepStick series use 0.11
                      // UltiMachine Einsy and Archim2 boards use 0.2
                      // Panucatt BSD2660 uses 0.1
                      // Watterott TMC5160 uses 0.075

// Select your stepper driver type
TMC2130Stepper driver(CS_PIN, R_SENSE);                           // Hardware SPI
bool vsense;



uint16_t rms_current(uint8_t CS, float Rsense = 0.11) {
  return (float)(CS+1)/32.0 * (vsense?0.180:0.325)/(Rsense+0.02) / 1.41421 * 1000;
}
void intSetup(){
    // Set up timer interrupt
  GCLK->PCHCTRL[TCC0_GCLK_ID].reg = GCLK_PCHCTRL_GEN_GCLK0_Val | GCLK_PCHCTRL_CHEN;
  NVIC_EnableIRQ(TCC0_0_IRQn);

  // Set up TCC0
  Tcc* TC = (Tcc*) TCC0;
  TC->CTRLA.reg &= ~TCC_CTRLA_ENABLE;  // Disable TCC0
  while (TC->SYNCBUSY.reg);

  TC->CTRLA.reg |= TCC_CTRLA_PRESCALER_DIV1 | TCC_CTRLA_ENABLE; // Enable TCC0 with prescaler 1
  while (TC->SYNCBUSY.reg);

  TC->WAVE.reg |= TCC_WAVE_WAVEGEN_NFRQ;
  while (TC->SYNCBUSY.reg);

  TC->PER.reg = F_CPU / 1000 * period / 1000;
  while (TC->SYNCBUSY.reg);

  TC->INTENSET.reg = TCC_INTENSET_OVF;
  Serial.println("setup");
}

// TCC3 Interrupt Service Routine
void TCC0_0_Handler() {
  
    pulseState = !pulseState;
    counter = 0;
    digitalWrite(STEP_PIN, pulseState);
    intFlag = 1;

  // Clear interrupt flag
  Tcc* TC = (Tcc*) TCC0;
  TC->INTFLAG.reg = TCC_INTFLAG_OVF;
    
}

void setup() {
  
  Serial.begin(115200);
  delay(5000);
  pinMode(EN_PIN, OUTPUT);
  pinMode(STEP_PIN, OUTPUT);
  pinMode(DIR_PIN, OUTPUT);
  digitalWrite(EN_PIN, LOW);      // Enable driver in hardware
  digitalWrite(DIR_PIN, HIGH);

                                  // Enable one according to your setup
SPI.begin();                    // SPI drivers
//SERIAL_PORT.begin(115200);      // HW UART drivers
//driver.beginSerial(115200);     // SW UART drivers
  driver.begin();
  delay(100);
  
int tempMicroStep; 
  if(MICROSTEPS == 1){
    tempMicroStep = 0;
  }
  else{
    tempMicroStep = MICROSTEPS;
  }
 driver.toff(3);
  driver.blank_time(24);
  driver.rms_current(1000); // mA
  driver.microsteps(tempMicroStep);
  //driver.chm(0);
  driver.hysteresis_start(1);
  driver.hysteresis_end(5);
  //driver.TCOOLTHRS(0xFFFFF); // 20bit max
  //driver.THIGH(1);
  //driver.semin(1);
  //driver.semax(2);
  driver.sfilt(0);
  //driver.sedn(0b01);
  
  driver.sgt(STALL_VALUE);

//driver.en_pwm_mode(true);       // Toggle stealthChop on TMC2130/2160/5130/5160

/*delay(3000);
Serial.print(period);
Serial.println(" uSec");
delay(3000);
*/
intSetup();

delay(100);
//driver.rms_current(); // mA

Serial.println("end setup");
}
static uint32_t last_time=0;


void loop() {
  
  uint32_t ms = millis();

  if((ms-last_time) > 100) { //run every 0.1s
    last_time = ms;

    DRV_STATUS_t drv_status{0};
    drv_status.sr = driver.DRV_STATUS();

    //Serial.print("0 ");
    Serial.print(0);
    Serial.print(",");
    Serial.print(200);    
    Serial.print(",");
    Serial.println(drv_status.sg_result, DEC);
    
    //Serial.println(driver.cs2rms(drv_status.cs_actual), DEC);
  }
  /*
  if(intFlag == true){
    Serial.println("INTERRUPT");
    intFlag = 0;
  }
  */
  delay(5);
}
