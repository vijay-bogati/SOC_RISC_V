/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart_formats_78.c
 Module/class Name             : UART line format test
 Author                        : Vijay Bogati
 Description                   : UART1 line formats with 7 and 8 data bits, in internal loopback
***************************************************************/
#include "uart_formats.h"

int main(void) {
  adr_test_begin("ADR SoC UART line format test, 7 and 8 bits");
  test_formats(2, 3);
  reg_write32(U1 + UART_MCR, 0);
  return adr_test_end();
}
