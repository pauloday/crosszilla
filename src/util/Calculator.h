#pragma once

#include <string>

// What someone types on the calculator, and what it comes to. No Arduino in here.
class Calculator {
 public:
  // Digits and . + - * / %, 'p' for a parenthesis, 'b' for backspace, 'c' to clear, '=' for the result.
  void press(char key);

  // The sum as it is shown, with separators and × ÷ −. Empty while there is only one number.
  std::string sum() const;
  // The number under it: of the sum as far as it goes. Empty when it has none, as after a division by zero.
  std::string result() const;
  // After '=': the next digit starts a new sum, and an operator goes on with the result.
  bool finished() const { return finished_; }

  // The keys for a sum in a text, as "3x4", "1,200 * 1.5 =" or "(7 − 2) ÷ 3"; empty when it is something else.
  static std::string sumIn(const std::string& text);

  const std::string& typed() const { return typed_; }
  void restore(const std::string& typed, bool finished);

 private:
  std::string typed_;
  bool finished_ = false;
};
