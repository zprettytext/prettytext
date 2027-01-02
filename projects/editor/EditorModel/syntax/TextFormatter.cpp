#include "stdafx.h"
#include "TextFormatter.h"

#include "nlohmann/json.hpp"

#include <cctype>

namespace editor_model {
namespace {

std::string ToLower(std::string value) {
  for (char& c : value) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return value;
}

}  // namespace

bool TextFormatter::CanFormat(const std::string& language) {
  return ToLower(language) == "json";
}

bool TextFormatter::Format(const std::string& language, const std::string& input,
                           std::string& output) {
  if (!CanFormat(language)) return false;
  return FormatJson(input, output);
}

bool TextFormatter::FormatJson(const std::string& input, std::string& output) {
  try {
    auto j = nlohmann::json::parse(input, nullptr, false);
    if (j.is_discarded()) {
      return false;
    }
    output = j.dump(4);  // 4 spaces indentation
    return true;
  } catch (...) {
    return false;
  }
}

}  // namespace editor_model
