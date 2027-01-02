#pragma once

#include <string>

namespace editor_model {

// Language-aware document formatter. This used to live in LanguageMgrClient,
// which has been removed together with the out-of-process syntax agent.
class TextFormatter {
public:
  // True when a formatter is registered for `language`.
  static bool CanFormat(const std::string& language);

  // Formats `input` into `output`. Returns false when there is no formatter for
  // `language` or the input cannot be parsed.
  static bool Format(const std::string& language, const std::string& input, std::string& output);

private:
  static bool FormatJson(const std::string& input, std::string& output);
};

}  // namespace editor_model
