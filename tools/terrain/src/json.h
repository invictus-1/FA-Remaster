// A small reader for the settings file. Every word that no step asked for is an error at the end (Unused), so a typing
// mistake never passes in silence.
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace terrain {

class Json {
 public:
  enum Kind { kNull, kBool, kNumber, kText, kList, kObject };
  Kind kind = kNull;
  bool flag = false;
  double number = 0;
  std::string text;
  std::vector<Json> list;
  std::vector<std::pair<std::string, Json>> fields;
  mutable bool used = false;

  // Comments (// to the end of the line) are allowed. Throws std::runtime_error with the line number.
  static Json Parse(const std::string& s);

  const Json* Find(const char* name) const;  // marks it used
  double Num(const char* name, double otherwise) const;
  bool Flag(const char* name, bool otherwise) const;
  std::string Text(const char* name, const std::string& otherwise) const;
  std::string Name(const char* name, const std::string& otherwise) const;      // a text that is a name (IsName)
  std::string GamePath(const char* name, const std::string& otherwise) const;  // a text that is a path in the game: it goes into the game's own files as it is
  std::vector<double> Numbers() const;  // of a list
  double In(const char* name, double usual, double lowest, double highest) const;  // Num, but throws when it lies outside
  // Names of fields nobody asked for, with their path.
  void Unused(const std::string& path, std::vector<std::string>* out) const;
};
bool IsName(const std::string& text);  // letters, digits, _ and -, 1 to 64 of them

}  // namespace terrain
