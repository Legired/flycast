/*
	Copyright 2026 njz3

	This file is part of Flycast.

	A real NFC card reader of the PC, in place of the emulated card (the [naomi] options CardReader and
	CardReaderDevice), ported from windowsloader's nfcreader.cpp:
	  CardReader        EMULATED (the default): no real reader, the Insert Card button and the card files as before
	                    PCSC: a PC/SC reader (ACS ACR122U, Sony RC-S300/RC-S380, any CCID one): winscard.dll on Windows,
	                    libpcsclite.so.1 on Linux, both loaded only when chosen
	                    PN532: an NXP PN532 board on a serial port (HSU, 115200 bauds)
	                    SEGA: a Sega Aime reader on a serial port (837-15396, 837-15286, or an Arduino one), 115200 bauds
	                    PICO: an AIC Pico (whowechina/aic_pico) on its "AIC Pico AIME Port", spoken to as the Sega reader
	  CardReaderDevice  PCSC: a part of the reader's name, empty for the first one; PN532 and SEGA: the port, COM5 or
	                    /dev/ttyUSB0 (COM5:38400 for another speed); PICO: empty to find its AIME port by itself, or it
	The cards: a MIFARE Classic Aime or Banapass (its access code read from block 2 with the Aime's or the Banapass's
	key), or a FeliCa (its access code the IDm in decimal, as ArcServer and ARTEMiS make it). Windows and Linux only.
	What the card does: card_reader.cpp (realCardPoll).
 */
#pragma once

namespace nfc
{

enum NfcReaderMode
{
	NFC_READER_EMULATED,
	NFC_READER_PCSC,
	NFC_READER_PN532,
	NFC_READER_SEGA,
	NFC_READER_PICO
};

enum NfcCardType
{
	NFC_CARD_NONE,
	NFC_CARD_MIFARE,
	NFC_CARD_FELICA
};

struct NfcCard
{
	int type;                     // NFC_CARD_MIFARE or NFC_CARD_FELICA
	unsigned char uid[10];        // MIFARE: its UID (4 or 7 bytes); FeliCa: its IDm
	int uidLength;
	unsigned char idm[8], pmm[8]; // FeliCa
	unsigned char blocks[3][16];  // MIFARE: sector 0's blocks 0 to 2, when its key was known
	int blocksRead;               // 1: blocks read (Aime or Banapass key)
	int banapass;                 // the Banapass key opened it
	unsigned char access[10];     // the access code, BCD (20 digits): block 2's, else made of the ID
	unsigned serial;              // changes each time a card is put on the reader
};

// NFC_READER_EMULATED, or the real reader chosen (read once)
NfcReaderMode nfcReaderMode();

// The card on the real reader now: true and *card, false for none (or the emulated card chosen). The first call
// starts the reader's thread: a card already on it is seen a moment later
bool nfcReaderCard(NfcCard *card);

// The card's access code as its 20 digits
void nfcAccessDigits(const NfcCard *card, char out[21]);

}
