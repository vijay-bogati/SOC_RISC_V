/***************************************************************
 Project name                  : ADR SoC
 File Name                     : aes.c
 Module/class Name             : main (test 'aes')
 Author                        : Vijay Bogati
 Description                   : AES test, using the published example vectors from FIPS-197
***************************************************************/

// ADR SoC - AES test, using the published example vectors from FIPS-197.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define AES AES_BASE

// FIPS-197 Appendix C: one plaintext, and the same key pattern at three lengths.
static const uint32_t plain_c[4] = {0x00112233, 0x44556677, 0x8899AABB, 0xCCDDEEFF};
static const uint32_t key_c[8] = {0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F,
                                  0x10111213, 0x14151617, 0x18191A1B, 0x1C1D1E1F};
static const uint32_t cipher_128[4] = {0x69C4E0D8, 0x6A7B0430, 0xD8CDB780, 0x70B4C55A};
static const uint32_t cipher_192[4] = {0xDDA97CA4, 0x864CDFE0, 0x6EAF70A0, 0xEC0D7191};
static const uint32_t cipher_256[4] = {0x8EA2B7CA, 0x516745BF, 0xEAFC4990, 0x4B496089};

// FIPS-197 Appendix B: a second, unrelated key and plaintext.
static const uint32_t plain_b[4] = {0x3243F6A8, 0x885A308D, 0x313198A2, 0xE0370734};
static const uint32_t key_b[8] = {0x2B7E1516, 0x28AED2A6, 0xABF71588, 0x09CF4F3C};
static const uint32_t cipher_b[4] = {0x3925841D, 0x02DC09FB, 0xDC118597, 0x196A0B32};

void adr_irq_clear(uint32_t id) {
  if (id == SRC_AES) reg_write32(AES + AES_STATUS, AES_STATUS_DONE);
}

// Each vector runs twice: encrypt the plaintext, then decrypt the result back.
static void test_vectors(void) {
  static const struct {
    const char *enc_name, *dec_name;
    uint32_t size;  // CTRL key size: 0 = 128, 1 = 192, 2 = 256 bits
    int key_words;
    const uint32_t *key, *plain, *cipher;
  } vectors[] = {
      {"AES-128 encrypts the FIPS-197 C.1 vector", "AES-128 decrypts it", 0, 4, key_c, plain_c, cipher_128},
      {"AES-192 encrypts the FIPS-197 C.2 vector", "AES-192 decrypts it", 1, 6, key_c, plain_c, cipher_192},
      {"AES-256 encrypts the FIPS-197 C.3 vector", "AES-256 decrypts it", 2, 8, key_c, plain_c, cipher_256},
      {"AES-128 encrypts the FIPS-197 B vector", "and decrypts it", 0, 4, key_b, plain_b, cipher_b},
  };
  for (int v = 0; v < 4; v++) {
    for (int decrypt = 0; decrypt < 2; decrypt++) {
      const uint32_t *in = decrypt ? vectors[v].cipher : vectors[v].plain;
      const uint32_t *want = decrypt ? vectors[v].plain : vectors[v].cipher;
      for (int i = 0; i < 8; i++)
        reg_write32(AES + AES_KEY(i), i < vectors[v].key_words ? vectors[v].key[i] : 0);
      for (int i = 0; i < 4; i++) reg_write32(AES + AES_IN(i), in[i]);
      reg_write32(AES + AES_CTRL, AES_CTRL_START | (decrypt ? AES_CTRL_DECRYPT : 0) |
                                      AES_CTRL_KEY(vectors[v].size));
      int ok = reg_poll32(AES + AES_STATUS, AES_STATUS_DONE, AES_STATUS_DONE);
      for (int i = 0; i < 4; i++) ok &= reg_read32(AES + AES_OUT(i)) == want[i];
      reg_write32(AES + AES_STATUS, AES_STATUS_DONE);
      check(decrypt ? vectors[v].dec_name : vectors[v].enc_name, ok);
    }
  }
}

static void test_control(void) {
  reg_check32("idle and not done after those runs", AES + AES_STATUS, 0);

  // Changing only the key must change the result, proving nothing is left over.
  for (int i = 0; i < 8; i++) reg_write32(AES + AES_KEY(i), i < 4 ? key_b[i] : 0);
  for (int i = 0; i < 4; i++) reg_write32(AES + AES_IN(i), plain_c[i]);
  reg_write32(AES + AES_CTRL, AES_CTRL_START | AES_CTRL_KEY(0));
  uint32_t busy_seen = reg_read32(AES + AES_STATUS) & AES_STATUS_BUSY;
  reg_poll32(AES + AES_STATUS, AES_STATUS_DONE, AES_STATUS_DONE);
  check("busy is set during a run", busy_seen != 0);
  reg_check_mask32("done is set after a run", AES + AES_STATUS, AES_STATUS_BUSY | AES_STATUS_DONE,
                   AES_STATUS_DONE);
  int differs = 0;
  for (int i = 0; i < 4; i++) differs |= reg_read32(AES + AES_OUT(i)) != cipher_128[i];
  check("a different key gives a different result", differs);
  reg_write32(AES + AES_STATUS, AES_STATUS_DONE);
  reg_check_mask32("writing status clears done", AES + AES_STATUS, AES_STATUS_DONE, 0);

  // Key registers are write-only.
  check("key registers do not read back",
        reg_read32(AES + AES_KEY(0)) == 0 && reg_read32(AES + AES_KEY(1)) == 0);
}

static void test_interrupt(void) {
  for (int i = 0; i < 8; i++) reg_write32(AES + AES_KEY(i), i < 4 ? key_c[i] : 0);
  for (int i = 0; i < 4; i++) reg_write32(AES + AES_IN(i), plain_c[i]);

  // With the AES interrupt enable off, a run must not reach the PLIC.
  reg_write32(PLIC_BASE + PLIC_PRIORITY(SRC_AES), 1);
  reg_write32(PLIC_BASE + PLIC_THRESHOLD(CTX_M), 0);
  reg_write32(PLIC_BASE + PLIC_ENABLE(CTX_M), 1U << SRC_AES);
  reg_write32(AES + AES_IRQ_EN, 0);
  reg_write32(AES + AES_CTRL, AES_CTRL_START | AES_CTRL_KEY(0));
  reg_poll32(AES + AES_STATUS, AES_STATUS_DONE, AES_STATUS_DONE);
  reg_check_mask32("no interrupt when not enabled", PLIC_BASE + PLIC_PENDING, 1U << SRC_AES, 0);
  reg_write32(AES + AES_STATUS, AES_STATUS_DONE);

  irq_enable_only(SRC_AES);
  reg_write32(AES + AES_IRQ_EN, 1);
  reg_write32(AES + AES_CTRL, AES_CTRL_START | AES_CTRL_KEY(0));
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_AES);
  reg_write32(AES + AES_IRQ_EN, 0);
  check("done raises the AES interrupt", irq_count == 1 && irq_last_id == SRC_AES);
  check("result is right when run under interrupt",
        reg_read32(AES + AES_OUT(0)) == cipher_128[0] && reg_read32(AES + AES_OUT(3)) == cipher_128[3]);
}

int main(void) {
  adr_test_begin("ADR SoC AES test");
  test_vectors();
  test_control();
  test_interrupt();
  return adr_test_end();
}
