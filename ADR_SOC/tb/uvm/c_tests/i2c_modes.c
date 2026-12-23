/***************************************************************
 Project name                  : ADR SoC
 File Name                     : i2c_modes.c
 Module/class Name             : I2C mode test
 Author                        : Vijay Bogati
 Description                   : I2C transfer lengths, repeated START and missing acknowledges
***************************************************************/

#define I2C_NACK_TEST
#include "i2c_modes.h"

int main(void) {
  adr_test_begin("ADR SoC I2C mode test");
  test_i2c_modes();
  return adr_test_end();
}
