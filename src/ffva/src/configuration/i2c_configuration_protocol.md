## ReSpeaker I2C Configuration Protocol

This document is intended to help you use a I2C master device to talk to ReSpeaker, which works as a I2C slave device.

### Configuration Command Overview

The configuration resource has the ID 241.

| Command | Name | Access | Value |
| --- | --- | --- | --- |
| 0x00 | VNR value | read | uint8, 0 to 100 |
| 0x30 | Channel 0 stage | read, write | uint8, 0 to 5 |
| 0x40 | Channel 1 stage | read, write | uint8, 0 to 5 |
| 0x50 | AGC adapt | read, write | uint8, 0 or 1 |
| 0x51 | AGC gain | read, write | float32, 0 to 10000 |
| 0x52 | AGC maximum gain | read, write | float32, 0 to 10000 |
| 0x53 | AGC minimum gain | read, write | float32, 0 to 10000 |
| 0x54 | AGC loss control | read, write | uint8, 0 or 1 |

The stages are 0 (microphone), 1 (AEC), 2 (IC), 3 (NS), 4 (AGC) and 5 (echo reference at 16 kHz). While a channel has stage 5, stage 2 gives the echo reference too.

A float32 is an IEEE 754 single in little-endian byte order. A gain is a linear factor.

The AGC commands change the AGC after the current audio frame. A read gives the value that the AGC used for the last frame. The values go back to the defaults at a reset: adapt 1, gain 500, maximum gain 1000, minimum gain 0, loss control 0.

A write of AGC gain sets the gain one time. When AGC adapt is 1, the AGC then changes the gain again.

AGC loss control 1 sets the loss control values of the `AGC_PROFILE_COMMS` profile of lib_agc. The AGC then decreases the output during far-end audio and increases the gain only during near-end speech.

The device ignores a write with an incorrect length or a value out of range. A read with an incorrect length gives the status `SERVICER_WRONG_COMMAND_LEN` (66) in the first byte.


### DFU Command Overview


### Reading I2C Register


### Writing I2C Register


