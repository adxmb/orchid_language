#include "orchid/value.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <type_traits>

namespace orchid {

// ---------- Releasing values ----------

namespace detail {

namespace {
std::vector<std::shared_ptr<const void>>& pending() {
  thread_local std::vector<std::shared_ptr<const void>> list;
  return list;
}
}  // namespace

unsigned& release_depth() {
  thread_local unsigned depth = 0;
  return depth;
}

void push_pending(std::shared_ptr<const void> p) { pending().push_back(std::move(p)); }

void drain_pending() {
  std::vector<std::shared_ptr<const void>>& list = pending();
  while (!list.empty()) {
    std::shared_ptr<const void> p = std::move(list.back());
    list.pop_back();
    ++release_depth();
    p.reset();  // this can call release again, one level deeper
    --release_depth();
  }
}

}  // namespace detail

void Value::release() {
  std::visit(
      [](auto& alt) {
        using T = std::decay_t<decltype(alt)>;
        if constexpr (std::is_same_v<T, List>) {
          detail::release(alt.head);
        } else if constexpr (!std::is_same_v<T, std::monostate> && !std::is_same_v<T, bool> &&
                             !std::is_same_v<T, int64_t> && !std::is_same_v<T, double>) {
          detail::release(alt);  // a shared_ptr
        }
      },
      data_);
  data_ = std::monostate{};
}

Cons::~Cons() {
  head.release();
  detail::release(tail.head);
}
Tuple::~Tuple() {
  for (Value& v : items) v.release();
}
Record::~Record() {
  for (auto& f : fields) f.second.release();
}
Ctor::~Ctor() { arg.release(); }
Ref::~Ref() { value.release(); }
Lazy::~Lazy() {
  value.release();
  detail::release(env);
}
Function::~Function() {
  for (Value& v : bound) v.release();
  detail::release(env);
  detail::release(original);
}

const Value* Record::find(std::string_view name) const {
  for (const auto& f : fields)
    if (f.first == name) return &f.second;
  return nullptr;
}

// ---------- Making values ----------

Value Value::boolean(bool b) {
  Value v;
  v.data_ = b;
  return v;
}
Value Value::integer(int64_t i) {
  Value v;
  v.data_ = i;
  return v;
}
Value Value::real(double d) {
  Value v;
  v.data_ = d;
  return v;
}
Value Value::string(std::string s) {
  Value v;
  v.data_ = std::make_shared<const std::string>(std::move(s));
  return v;
}
Value Value::empty_list() {
  Value v;
  v.data_ = List{};
  return v;
}
Value Value::from_list(List l) {
  Value v;
  v.data_ = std::move(l);
  return v;
}
Value Value::cons(Value head, const List& tail) {
  auto cell = std::make_shared<Cons>();
  cell->head = std::move(head);
  cell->tail = tail;
  return from_list(List{std::move(cell)});
}
Value Value::list(std::vector<Value> items) {
  List result;
  for (size_t i = items.size(); i-- > 0;) {
    auto cell = std::make_shared<Cons>();
    cell->head = std::move(items[i]);
    cell->tail = std::move(result);
    result = List{std::move(cell)};
  }
  return from_list(std::move(result));
}
Value Value::tuple(std::vector<Value> items) {
  auto t = std::make_shared<Tuple>();
  t->items = std::move(items);
  Value v;
  v.data_ = std::move(t);
  return v;
}
Value Value::record(std::vector<std::pair<std::string, Value>> fields) {
  auto r = std::make_shared<Record>();
  r->fields = std::move(fields);
  Value v;
  v.data_ = std::move(r);
  return v;
}
Value Value::ctor(std::string name) {
  auto c = std::make_shared<Ctor>();
  c->name = std::move(name);
  Value v;
  v.data_ = std::move(c);
  return v;
}
Value Value::ctor(std::string name, Value arg) {
  auto c = std::make_shared<Ctor>();
  c->name = std::move(name);
  c->has_arg = true;
  c->arg = std::move(arg);
  Value v;
  v.data_ = std::move(c);
  return v;
}
Value Value::ref(Value content) {
  auto r = std::make_shared<Ref>();
  r->value = std::move(content);
  Value v;
  v.data_ = std::move(r);
  return v;
}
Value Value::function(std::shared_ptr<Function> f) {
  Value v;
  v.data_ = std::move(f);
  return v;
}
Value Value::lazy(std::shared_ptr<Lazy> l) {
  Value v;
  v.data_ = std::move(l);
  return v;
}

std::vector<Value> Value::list_items() const {
  std::vector<Value> out;
  for (const Cons* c = as_list().head.get(); c != nullptr; c = c->tail.head.get())
    out.push_back(c->head);
  return out;
}

// ---------- Text ----------

std::string format_float(double d) {
  if (std::isnan(d)) return "nan";
  if (std::isinf(d)) return d < 0 ? "-inf" : "inf";
  // Find the shortest number of digits that reads back as the same value. `%e` gives the
  // digits and the exponent, so we can choose the layout ourselves.
  char buf[48];
  int digits = 1;
  for (; digits <= 17; ++digits) {
    std::snprintf(buf, sizeof buf, "%.*e", digits - 1, d);
    if (std::strtod(buf, nullptr) == d) break;
  }
  if (digits > 17) std::snprintf(buf, sizeof buf, "%.16e", d);
  std::string text = buf;
  const bool negative = std::signbit(d);
  if (negative) text.erase(0, 1);
  const size_t e_at = text.find('e');
  const int exponent = std::atoi(text.c_str() + e_at + 1);
  std::string mantissa = text.substr(0, e_at);  // "d" or "d.ddd"
  std::string sig;                              // the significant digits, without the point
  for (char c : mantissa)
    if (c != '.') sig += c;
  std::string out;
  // Plain layout for 1e-6 <= |d| < 1e21. A whole number always shows ".0".
  if (d == 0.0 || (exponent >= -6 && exponent < 21)) {
    if (d == 0.0) {
      out = "0.0";
    } else if (exponent < 0) {
      out = "0." + std::string(static_cast<size_t>(-exponent - 1), '0') + sig;
    } else if (static_cast<size_t>(exponent) + 1 >= sig.size()) {
      out = sig + std::string(static_cast<size_t>(exponent) + 1 - sig.size(), '0') + ".0";
    } else {
      out = sig.substr(0, static_cast<size_t>(exponent) + 1) + "." +
            sig.substr(static_cast<size_t>(exponent) + 1);
    }
  } else {
    out = text;  // exponent layout, for example "1e+21", "1.5e-07"
  }
  return negative ? "-" + out : out;
}

namespace {

constexpr int kMaxShowDepth = 100;

void append_quoted(std::string& out, const std::string& s) {
  out += '"';
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      case '\0': out += "\\0"; break;
      case '$': out += (i + 1 < s.size() && s[i + 1] == '{') ? "\\$" : "$"; break;
      default: out += c;
    }
  }
  out += '"';
}

// An argument of a constructor needs parentheses when it is itself a constructor with
// an argument, or a negative number.
bool needs_parens(const Value& v) {
  if (v.is_ctor()) return v.as_ctor().has_arg;
  if (v.is_int()) return v.as_int() < 0;
  if (v.is_float()) return std::signbit(v.as_float());
  return false;
}

void write_value(std::string& out, const Value& v, bool quote_strings, int depth) {
  if (depth > kMaxShowDepth) {
    out += "...";
    return;
  }
  switch (v.kind()) {
    case Value::Kind::Unit: out += "()"; break;
    case Value::Kind::Bool: out += v.as_bool() ? "true" : "false"; break;
    case Value::Kind::Int: out += std::to_string(v.as_int()); break;
    case Value::Kind::Float: out += format_float(v.as_float()); break;
    case Value::Kind::String:
      if (quote_strings)
        append_quoted(out, v.as_string());
      else
        out += v.as_string();
      break;
    case Value::Kind::List: {
      out += '[';
      bool first = true;
      for (const Cons* c = v.as_list().head.get(); c != nullptr; c = c->tail.head.get()) {
        if (!first) out += ", ";
        first = false;
        write_value(out, c->head, true, depth + 1);
      }
      out += ']';
      break;
    }
    case Value::Kind::Tuple: {
      out += '(';
      bool first = true;
      for (const Value& item : v.as_tuple().items) {
        if (!first) out += ", ";
        first = false;
        write_value(out, item, true, depth + 1);
      }
      out += ')';
      break;
    }
    case Value::Kind::Record: {
      out += "{ ";
      bool first = true;
      for (const auto& f : v.as_record().fields) {
        if (!first) out += ", ";
        first = false;
        out += f.first + " = ";
        write_value(out, f.second, true, depth + 1);
      }
      out += " }";
      break;
    }
    case Value::Kind::Ctor: {
      const Ctor& c = v.as_ctor();
      out += c.name;
      if (c.has_arg) {
        out += ' ';
        bool parens = needs_parens(c.arg);
        if (parens) out += '(';
        write_value(out, c.arg, true, depth + 1);
        if (parens) out += ')';
      }
      break;
    }
    case Value::Kind::Function: {
      const Function& f = *v.as_function();
      out += f.kind == Function::Kind::Builtin ? "<builtin " : "<fun ";
      out += f.name.empty() ? "?" : f.name;
      out += '>';
      break;
    }
    case Value::Kind::Ref:
      out += "ref ";
      if (needs_parens(v.as_ref().value)) {
        out += '(';
        write_value(out, v.as_ref().value, true, depth + 1);
        out += ')';
      } else {
        write_value(out, v.as_ref().value, true, depth + 1);
      }
      break;
    case Value::Kind::Lazy: out += "<lazy>"; break;
  }
}

}  // namespace

std::string show_value(const Value& v) {
  std::string out;
  write_value(out, v, true, 0);
  return out;
}

std::string display_value(const Value& v) {
  std::string out;
  write_value(out, v, false, 0);
  return out;
}

std::string type_name(const Value& v) {
  switch (v.kind()) {
    case Value::Kind::Unit: return "unit";
    case Value::Kind::Bool: return "bool";
    case Value::Kind::Int: return "int";
    case Value::Kind::Float: return "float";
    case Value::Kind::String: return "string";
    case Value::Kind::List: return "list";
    case Value::Kind::Tuple: return "tuple";
    case Value::Kind::Record: return "record";
    case Value::Kind::Ctor: return "constructor value";
    case Value::Kind::Function: return "function";
    case Value::Kind::Ref: return "ref";
    case Value::Kind::Lazy: return "lazy value";
  }
  return "value";
}

std::string describe_value(const Value& v) {
  if (v.is_function()) return "a function";
  std::string text = show_value(v);
  if (text.size() > 40) text = text.substr(0, 37) + "...";
  if (v.is_ctor()) return text;
  return type_name(v) + " " + text;
}

// ---------- Equality ----------

namespace {

constexpr int kMaxEqualityDepth = 1000;

Equality equal_at(const Value& a, const Value& b, int depth) {
  if (depth > kMaxEqualityDepth) return Equality::Incomparable;
  if (a.is_number() && b.is_number()) {
    if (a.is_int() && b.is_int())
      return a.as_int() == b.as_int() ? Equality::Equal : Equality::NotEqual;
    return a.as_number() == b.as_number() ? Equality::Equal : Equality::NotEqual;
  }
  if (a.is_function() || a.is_lazy() || b.is_function() || b.is_lazy())
    return Equality::Incomparable;
  if (a.kind() != b.kind()) return Equality::NotEqual;

  switch (a.kind()) {
    case Value::Kind::Unit: return Equality::Equal;
    case Value::Kind::Bool:
      return a.as_bool() == b.as_bool() ? Equality::Equal : Equality::NotEqual;
    case Value::Kind::String:
      return a.as_string() == b.as_string() ? Equality::Equal : Equality::NotEqual;
    case Value::Kind::List: {
      const Cons* x = a.as_list().head.get();
      const Cons* y = b.as_list().head.get();
      while (x != nullptr && y != nullptr) {
        Equality r = equal_at(x->head, y->head, depth + 1);
        if (r != Equality::Equal) return r;
        x = x->tail.head.get();
        y = y->tail.head.get();
      }
      return (x == nullptr && y == nullptr) ? Equality::Equal : Equality::NotEqual;
    }
    case Value::Kind::Tuple: {
      const auto& x = a.as_tuple().items;
      const auto& y = b.as_tuple().items;
      if (x.size() != y.size()) return Equality::NotEqual;
      for (size_t i = 0; i < x.size(); ++i) {
        Equality r = equal_at(x[i], y[i], depth + 1);
        if (r != Equality::Equal) return r;
      }
      return Equality::Equal;
    }
    case Value::Kind::Record: {
      const Record& x = a.as_record();
      const Record& y = b.as_record();
      if (x.fields.size() != y.fields.size()) return Equality::NotEqual;
      for (const auto& f : x.fields) {
        const Value* other = y.find(f.first);
        if (other == nullptr) return Equality::NotEqual;
        Equality r = equal_at(f.second, *other, depth + 1);
        if (r != Equality::Equal) return r;
      }
      return Equality::Equal;
    }
    case Value::Kind::Ctor: {
      const Ctor& x = a.as_ctor();
      const Ctor& y = b.as_ctor();
      if (x.name != y.name || x.has_arg != y.has_arg) return Equality::NotEqual;
      return x.has_arg ? equal_at(x.arg, y.arg, depth + 1) : Equality::Equal;
    }
    case Value::Kind::Ref: return equal_at(a.as_ref().value, b.as_ref().value, depth + 1);
    default: return Equality::Incomparable;
  }
}

}  // namespace

Equality values_equal(const Value& a, const Value& b) { return equal_at(a, b, 0); }

}  // namespace orchid
