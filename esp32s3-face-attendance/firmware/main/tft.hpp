#pragma once
#include <string>

// SPI TFT (ST7789 / ILI9341). Shows the live camera picture with the face box,
// the recognised name and a banner for the final attendance result.
void tft_start();

// Big banner for a few seconds (app_cfg::TFT_RESULT_SHOW_MS). Texts may contain
// Vietnamese letters; they are shown without accents because the font is ASCII.
void tft_show_result(bool ok, const std::string &title, const std::string &detail, const std::string &uid = "");

// Called when the face is recognised (before / without the RFID card): shows the name in the
// HO TEN box, takes a photo of the person and shows the time. The RFID box is cleared until a card is read.
void tft_show_recognized(const std::string &name, int similarity_pct);
