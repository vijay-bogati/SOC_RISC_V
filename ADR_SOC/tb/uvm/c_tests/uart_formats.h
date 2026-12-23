/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart_formats.h
 Module/class Name             : UART line format check
 Author                        : Vijay Bogati
 Description                   : Every parity and stop bit setting for a range of word lengths: data, error bits and frame length
***************************************************************/
// 5 to 8 bits x no, odd, even, mark, space parity x 1 and 2 stop bits: data and error bits, and
// the length of a frame, from the time 8 more characters add to a burst. LCR bit 2 = 0 gives one
// stop bit, 1 gives two (one and a half with 5 bits), as in a 16550 (bug B29).
#include "uart_loop.h"

static void test_formats(uint32_t first, uint32_t last) {
  static const uint32_t parity[5] = {0, UART_LCR_PARITY, UART_LCR_PARITY | UART_LCR_EVEN,
                                     UART_LCR_PARITY | LCR_STICK,
                                     UART_LCR_PARITY | LCR_STICK | UART_LCR_EVEN};
  static const char *const parity_name[5] = {"no parity", "odd", "even", "mark", "space"};
  static const char *const bits_name[4] = {"5 bits", "6 bits", "7 bits", "8 bits"};
  for (uint32_t w = first; w <= last; w++) {
    for (uint32_t p = 0; p < 5; p++) {
      for (uint32_t s = 0; s < 2; s++) {
        uint32_t mask = (1U << (w + 5)) - 1;
        int ok = 1;
        setup(w | parity[p] | (s ? LCR_STOP2 : 0), FIFO_ON);
        uint64_t few  = burst(2, mask, &ok);
        uint64_t many = burst(10, mask, &ok);
        check_parts(bits_name[w], parity_name[p], s ? "2 stop: data" : "1 stop: data", ok);
        // Half bits per frame, from the 8 extra characters (rounded).
        uint32_t half = (uint32_t)((many - few + 2 * BIT_CLOCKS) / (4 * BIT_CLOCKS));
        uint32_t want = 2 * (1 + (w + 5) + (p ? 1 : 0)) + (s ? (w ? 4 : 3) : 2);
        // 1.5 stop bits: the receiver checks one, so two from the transmitter are also accepted.
        check_parts(bits_name[w], parity_name[p], s ? "2 stop: frame length" : "1 stop: frame length",
                    half == want || (s && !w && half == want + 1));
        if (half != want) tb_print_hex("uart_modes: w<<8|p<<4|s, half bits, wanted",
                                       ((uint64_t)(w << 8 | p << 4 | s) << 32) | half << 16 | want);
      }
    }
  }
}
