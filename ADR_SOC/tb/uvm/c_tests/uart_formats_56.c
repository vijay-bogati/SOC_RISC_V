/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart_formats_56.c
 Module/class Name             : UART line format test
 Author                        : Vijay Bogati
 Description                   : UART1 line formats with 5 and 6 data bits, in internal loopback
***************************************************************/
#include "uart_formats.h"

int main(void) {
  adr_test_begin("ADR SoC UART line format test, 5 and 6 bits");
  test_formats(0, 1);
  reg_write32(U1 + UART_MCR, 0);
  return adr_test_end();
}
