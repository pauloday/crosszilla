#include "Calculator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr size_t TYPED_MAX = 60;
constexpr size_t DIGITS_MAX = 12;  // in one number
constexpr int DIGITS_SHOWN = 10;
constexpr double PLAIN_MAX = 1e12;  // larger numbers, and those below the next, are shown with an exponent
constexpr double PLAIN_MIN = 1e-6;
constexpr char KEYS[] = "0123456789.+-*/%()";

bool isDigit(const char c) { return c >= '0' && c <= '9'; }
bool isOperator(const char c) { return c == '+' || c == '-' || c == '*' || c == '/'; }
bool endsValue(const char c) { return isDigit(c) || c == '.' || c == ')' || c == '%'; }

int openParentheses(const std::string& s) {
  return static_cast<int>(std::count(s.begin(), s.end(), '(') - std::count(s.begin(), s.end(), ')'));
}

// Where the number at the end of `s` starts; its size when there is none.
size_t lastNumber(const std::string& s) {
  size_t at = s.size();
  while (at > 0 && (isDigit(s[at - 1]) || s[at - 1] == '.')) --at;
  return at;
}

// sum = product { (+|-) product }, product = value { (*|/) value }, value = [-] (number | "(" sum ")") { "%" }
class Parser {
 public:
  explicit Parser(const char* text) : at_(text) {}
  bool run(double& out) {
    out = sum();
    return ok_ && *at_ == '\0' && std::isfinite(out);
  }

 private:
  double sum() {
    double total = product();
    while (ok_ && (*at_ == '+' || *at_ == '-')) {
      const char op = *at_++;
      percent_ = false;
      double next = product();
      if (percent_) next *= total;  // 80 + 10% is 88
      total = op == '+' ? total + next : total - next;
    }
    percent_ = false;
    return total;
  }
  double product() {
    double total = value();
    while (ok_ && (*at_ == '*' || *at_ == '/')) {
      const char op = *at_++;
      const double next = value();
      percent_ = false;  // only a term that is nothing but a percentage counts from the total
      total = op == '*' ? total * next : total / next;
    }
    return total;
  }
  double value() {
    if (*at_ == '-') {
      ++at_;
      return -value();
    }
    double number = 0;
    if (*at_ == '(') {
      ++at_;
      number = sum();
      if (*at_ == ')') {
        ++at_;
      } else {
        ok_ = false;
      }
    } else {
      char* end = nullptr;
      if (isDigit(*at_) || *at_ == '.') number = strtod(at_, &end);
      if (!end || end == at_) {
        ok_ = false;
        return 0;
      }
      at_ = end;
    }
    percent_ = false;
    for (; *at_ == '%'; ++at_) {
      number /= 100;
      percent_ = true;
    }
    return number;
  }

  const char* at_;
  bool ok_ = true;
  bool percent_ = false;
};

// The sum so far, without an operator at its end and with its parentheses closed.
bool evaluate(std::string s, double& out) {
  while (!s.empty() && (isOperator(s.back()) || s.back() == '(')) s.pop_back();
  if (s.empty()) return false;
  s.append(static_cast<size_t>(std::max(0, openParentheses(s))), ')');
  return Parser(s.c_str()).run(out);
}

std::string plain(const double value) {
  char text[48];
  const double size = std::fabs(value);
  if (size != 0 && (size >= PLAIN_MAX || size < PLAIN_MIN)) {
    snprintf(text, sizeof(text), "%.*g", DIGITS_SHOWN - 4, value);
    return text;
  }
  const int whole = size < 1 ? 1 : static_cast<int>(std::floor(std::log10(size))) + 1;
  snprintf(text, sizeof(text), "%.*f", std::max(0, DIGITS_SHOWN - whole), value);
  std::string out = text;
  if (out.find('.') != std::string::npos) {
    out.erase(out.find_last_not_of('0') + 1);
    if (out.back() == '.') out.pop_back();
  }
  return out == "-0" ? "0" : out;
}

// 1248.5 as 1,248.5.
void appendNumber(std::string& out, const std::string& number) {
  const size_t whole = std::min(number.find_first_not_of("0123456789"), number.size());
  for (size_t i = 0; i < number.size(); ++i) {
    if (i > 0 && i < whole && (whole - i) % 3 == 0) out += ',';
    out += number[i];
  }
}

std::string shownNumber(const std::string& number) {
  const bool negative = !number.empty() && number[0] == '-';
  std::string out = negative ? "\u2212" : "";
  appendNumber(out, negative ? number.substr(1) : number);
  return out;
}
}  // namespace

void Calculator::press(const char key) {
  if (key == 'c') {
    typed_.clear();
    finished_ = false;
    return;
  }
  if (key == '=') {
    double value = 0;
    if (sum().empty() || !evaluate(typed_, value)) return;
    if (typed_.back() == '.') typed_.pop_back();
    finished_ = true;
    return;
  }
  if (key == 'b') {
    if (!typed_.empty()) typed_.pop_back();
    finished_ = false;
    return;
  }
  if (finished_) {
    // An operator goes on with the result; everything else is a new sum.
    double value = 0;
    const bool goesOn = isOperator(key) || key == '%';
    typed_ = goesOn && evaluate(typed_, value) ? plain(value) : std::string();
    if (typed_.find('e') != std::string::npos) typed_.clear();  // too large or too small to type
    finished_ = false;
  }
  if (typed_.size() >= TYPED_MAX) return;
  // "5." and then an operator is "5".
  if (!isDigit(key) && key != '.' && !typed_.empty() && typed_.back() == '.') typed_.pop_back();
  const char last = typed_.empty() ? '\0' : typed_.back();
  if (isDigit(key) || key == '.') {
    if (last == ')' || last == '%') typed_ += '*';
    const size_t start = lastNumber(typed_);
    const std::string number = typed_.substr(start);
    if (key == '.') {
      if (number.find('.') != std::string::npos) return;
      if (number.empty()) typed_ += '0';
    } else {
      if (number.size() >= DIGITS_MAX) return;
      if (number == "0") typed_.pop_back();
    }
    typed_ += key;
  } else if (isOperator(key)) {
    if (last == '\0' || last == '(') {
      if (key == '-') typed_ += key;
    } else if (key == '-' && (last == '*' || last == '/')) {
      typed_ += key;
    } else {
      while (!typed_.empty() && isOperator(typed_.back())) typed_.pop_back();
      if (!typed_.empty() && typed_.back() != '(') typed_ += key;
    }
  } else if (key == '%') {
    if (endsValue(last)) typed_ += key;
  } else if (key == 'p') {
    if (openParentheses(typed_) > 0 && endsValue(last)) {
      typed_ += ')';
    } else {
      if (endsValue(last)) typed_ += '*';
      typed_ += '(';
    }
  }
}

std::string Calculator::sum() const {
  if (typed_.empty()) return {};
  // One number, also a negative one, is only shown below.
  if (typed_.find_first_not_of("0123456789.", typed_[0] == '-' ? 1 : 0) == std::string::npos) return {};
  std::string out;
  for (size_t i = 0; i < typed_.size();) {
    const char c = typed_[i];
    if (isDigit(c) || c == '.') {
      const size_t end = std::min(typed_.find_first_not_of("0123456789.", i), typed_.size());
      appendNumber(out, typed_.substr(i, end - i));
      i = end;
      continue;
    }
    const bool sign = c == '-' && (i == 0 || isOperator(typed_[i - 1]) || typed_[i - 1] == '(');
    const char* const shown = c == '*' ? "×" : c == '/' ? "÷" : c == '-' ? "−" : nullptr;
    const std::string symbol = shown ? shown : std::string(1, c);
    out += isOperator(c) && !sign ? " " + symbol + " " : symbol;
    ++i;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string Calculator::result() const {
  if (typed_.empty()) return "0";
  // A number that is being typed keeps its zeros and its point.
  if (sum().empty()) return shownNumber(typed_);
  double value = 0;
  return evaluate(typed_, value) ? shownNumber(plain(value)) : std::string();
}

void Calculator::restore(const std::string& typed, const bool finished) {
  typed_ = typed.find_first_not_of(KEYS) == std::string::npos ? typed.substr(0, TYPED_MAX) : std::string();
  finished_ = finished && !typed_.empty();
}

std::string Calculator::sumIn(const std::string& text) {
  static constexpr struct {
    const char* sign;
    char key;
  } SIGNS[] = {{"×", '*'}, {"·", '*'}, {"÷", '/'}, {"−", '-'}, {"–", '-'}};
  std::string out;
  bool space = false;
  bool operators = false;
  size_t end = text.find_last_not_of(" =");
  end = end == std::string::npos ? 0 : end + 1;
  for (size_t i = 0; i < end;) {
    char c = text[i];
    size_t length = 1;
    for (const auto& one : SIGNS) {
      if (text.compare(i, strlen(one.sign), one.sign) != 0) continue;
      c = one.key;
      length = strlen(one.sign);
    }
    if ((c == 'x' || c == 'X') && !out.empty() && endsValue(out.back())) c = '*';
    if (c == ' ') {
      space = true;
      ++i;
      continue;
    }
    if (c == ',') {
      // 1,200 or 1,5.
      const size_t after = std::min(text.find_first_not_of("0123456789", i + 1), end);
      if (out.empty() || !isDigit(out.back()) || after == i + 1) return {};
      ++i;
      if (after - i == 3) continue;
      c = '.';
      length = 0;
    } else if (c == '\0' || !strchr(KEYS, c)) {
      return {};
    }
    const bool number = isDigit(c) || c == '.';
    // "12 5" is no number, and "2(3)" is not for this calculator.
    if (space && number && !out.empty() && (isDigit(out.back()) || out.back() == '.')) return {};
    if (isOperator(c) && !out.empty() && endsValue(out.back())) operators = true;
    space = false;
    out += c;
    i += length;
    if (out.size() > TYPED_MAX) return {};
  }
  double value = 0;
  return operators && Parser(out.c_str()).run(value) ? out : std::string();
}
