#pragma once
#include <cstdint>
#include <string>
#include "deck_state.hpp"

// Helpers shared by the DeckState source files.
std::string trimText(std::string s);
bool parseHexColor(const std::string& hexStr, uint8_t& r, uint8_t& g, uint8_t& b);
void applyButtonBorder(DeckButton& button, const nlohmann::json& props);
