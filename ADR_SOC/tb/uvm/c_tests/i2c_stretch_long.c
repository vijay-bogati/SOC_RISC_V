/***************************************************************
 Project name                  : ADR SoC
 File Name                     : i2c_stretch_long.c
 Module/class Name             : I2C mode test
 Author                        : Vijay Bogati
 Description                   : The i2c_modes transfers with a device that stretches the clock 3000 ns per byte
***************************************************************/

#include "i2c_modes.h"

int main(void) {
  adr_test_begin("ADR SoC I2C mode test");
  test_i2c_modes();
  return adr_test_end();
}
