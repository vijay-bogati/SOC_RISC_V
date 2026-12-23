#!/usr/bin/env python3
#***************************************************************
# Project name                  : ADR SoC
# File Name                     : mk_flash_image.py
# Module/class Name             : QSPI boot image builder
# Author                        : Vijay Bogati
# Description                   : Builds the QSPI flash image (byte-per-line hex) that the boot ROM copies to SRAM
#***************************************************************
"""Usage: mk_flash_image.py program.bin flash.hex

Layout read by boot_rom.S (pins 1), in 32-bit words as the QSPI controller returns them, with the
first flash byte in bits 31:24: word 0 = BOOT_MAGIC, word 1 = image length in bytes, then the image
from flash address 8. Each little-endian program word is stored most significant byte first, so the
word the controller returns is the word the CPU stores to SRAM.
"""
import struct
import sys

BOOT_MAGIC = 0x41445242  # "ADRB", as in boot_rom.S and adr_soc_map.h
FLASH_BYTES = 65536      # the benches' QSPI model size

def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    image = open(sys.argv[1], 'rb').read()
    image += b'\0' * (-len(image) % 4)
    words = [BOOT_MAGIC, len(image)] + list(struct.unpack('<%dI' % (len(image) // 4), image))
    if 4 * len(words) > FLASH_BYTES:
        sys.exit('image of %d bytes does not fit the %d-byte flash' % (len(image), FLASH_BYTES))
    with open(sys.argv[2], 'w') as f:
        for w in words:
            for shift in (24, 16, 8, 0):
                f.write('%02x\n' % ((w >> shift) & 0xFF))

if __name__ == '__main__':
    main()
