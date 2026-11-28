// SPDX-License-Identifier: GPL-3.0-or-later
#include "beat/parse.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace w2b {

namespace {

// 演算子の優先順位．emit と同じ表（* %  >  + -  >  << >>  >  <）．
constexpr int kPrecLt = 4;
constexpr int kPrecShift = 5;
constexpr int kPrecAdd = 6;
constexpr int kPrecMul = 7;

constexpr double kMaxExactInteger = 9007199254740992.0;  // 2^53

constexpr const char* kOnlyIdivForm = "'/' and '|' are supported only in the form (a/b|0)";

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

bool is_name_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_name_char(char c) {
    return is_name_start(c) || is_digit(c);
}

enum class BinOp { Mul, Mod, Div, Add, Sub, Shl, Shr, Lt };

struct Operator {
    BinOp op;
    int prec;
    std::size_t length;
};

// 再帰下降（二項演算は優先順位法）のパーサ．
// ここでは文字列を IR の木にするだけで，コードとして実行はしない．
class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    ir::Program run() {
        if (text_.substr(0, 3) == "\xEF\xBB\xBF") {
            pos_ = 3;  // UTF-8 の BOM
        }
        parse_assignments();
        const Value root = parse_expr();
        const ir::NodePtr root_node = node_of(root);
        skip_space();
        if (!at_end()) {
            fail(peek() == '|' ? kOnlyIdivForm : "unexpected " + describe(peek()));
        }
        return ir::Program{std::move(tables_), root_node};
    }

private:
    // パース途中の値．divisor があるときは「素の除算 node / divisor」で，
    // `|0)` で閉じられて IDiv になるまで IR のノードではない．
    struct Value {
        ir::NodePtr node;
        int depth = 1;
        ir::NodePtr divisor;
        std::size_t slash_offset = 0;
    };

    // 括弧・?:・添字の入れ子を数える（パーサの再帰の深さを抑える）．
    class Nest {
    public:
        explicit Nest(Parser& parser) : parser_(parser) {
            if (++parser_.nesting_ > kMaxExpressionNesting) {
                parser_.fail("expression is nested too deeply");
            }
        }
        ~Nest() { --parser_.nesting_; }
        Nest(const Nest&) = delete;
        Nest& operator=(const Nest&) = delete;

    private:
        Parser& parser_;
    };

    // ---- エラー ----
    [[noreturn]] void fail_at(std::size_t offset, const std::string& message) const {
        throw ParseError("parse error at offset " + std::to_string(offset) + ": " + message);
    }

    [[noreturn]] void fail(const std::string& message) const { fail_at(pos_, message); }

    static std::string describe(char c) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u >= 33 && u <= 126) {
            return std::string("'") + c + "'";
        }
        constexpr char hex[] = "0123456789ABCDEF";
        return std::string("character 0x") + hex[u >> 4] + hex[u & 15];
    }

    // ---- 文字の読み取り ----
    bool at_end() const { return pos_ >= text_.size(); }

    // 現在の文字．末尾では '\0'．
    char peek() const { return at_end() ? '\0' : text_[pos_]; }

    void skip_space() {
        while (!at_end() && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r' || text_[pos_] == '\n')) {
            ++pos_;
        }
    }

    void expect(char c) {
        skip_space();
        if (at_end()) {
            fail(std::string("expected '") + c + "' but reached the end of input");
        }
        if (text_[pos_] != c) {
            fail(std::string("expected '") + c + "' but found " + describe(text_[pos_]));
        }
        ++pos_;
    }

    // 10 進の整数．pos_ は数字を指していること．
    double parse_number() {
        const std::size_t start = pos_;
        if (text_[pos_] == '0' && pos_ + 1 < text_.size() && is_digit(text_[pos_ + 1])) {
            // 非 strict の JS は 010 を 8 進（= 8）として読む．10 進として読むとプレイヤーと値がずれる．
            fail_at(start, "numbers with a leading zero are not supported (JavaScript reads them as octal)");
        }
        double value = 0.0;
        while (!at_end() && is_digit(text_[pos_])) {
            value = value * 10.0 + (text_[pos_] - '0');
            if (value > kMaxExactInteger) {
                fail_at(start, "number is too large");
            }
            ++pos_;
        }
        if (!at_end() && (is_name_start(text_[pos_]) || text_[pos_] == '.')) {
            fail_at(start, "only decimal integers are supported");
        }
        return value;
    }

    // 名前．pos_ は名前の先頭を指していること．
    std::string parse_name() {
        const std::size_t start = pos_;
        while (!at_end() && is_name_char(text_[pos_])) {
            ++pos_;
        }
        return std::string(text_.substr(start, pos_ - start));
    }

    // 文字列リテラル．pos_ は開きの `"` を指していること．エスケープを解いた中身を返す．
    std::string parse_string() {
        const std::size_t start = pos_;
        ++pos_;
        std::string out;
        for (;;) {
            if (at_end()) {
                fail_at(start, "unterminated string");
            }
            const char c = text_[pos_];
            if (c == '"') {
                ++pos_;
                return out;
            }
            const unsigned char u = static_cast<unsigned char>(c);
            if (u < 32 || u > 126) {
                fail("string contains " + describe(c) + " (only printable ASCII is supported)");
            }
            if (c != '\\') {
                out += c;
                ++pos_;
                continue;
            }
            // emit が出すエスケープは \\ と \" と \?（c 方言のトライグラフ避け）だけ．
            if (pos_ + 1 >= text_.size()) {
                fail_at(start, "unterminated string");
            }
            const char escaped = text_[pos_ + 1];
            if (escaped != '\\' && escaped != '"' && escaped != '?') {
                fail("unsupported escape sequence in string");
            }
            out += escaped;
            pos_ += 2;
        }
    }

    // 同じ中身のテーブルがあればその番号を返す．なければ足す．
    std::size_t intern(std::string table) {
        const auto found = std::find(tables_.begin(), tables_.end(), table);
        if (found != tables_.end()) {
            return static_cast<std::size_t>(found - tables_.begin());
        }
        tables_.push_back(std::move(table));
        return tables_.size() - 1;
    }

    // ---- 文法 ----
    // 先頭の `名前="…",` の並び．
    void parse_assignments() {
        for (;;) {
            skip_space();
            const std::size_t start = pos_;
            if (!is_name_start(peek())) {
                return;
            }
            const std::string name = parse_name();
            skip_space();
            if (peek() != '=') {
                pos_ = start;  // 代入ではなかった．式として読み直す
                return;
            }
            ++pos_;
            if (name == "t") {
                fail_at(start, "cannot assign to 't'");
            }
            if (find_name(name)) {
                fail_at(start, "name '" + name + "' is defined twice");
            }
            skip_space();
            if (peek() != '"') {
                fail("expected a string literal after '='");
            }
            const std::size_t table = intern(parse_string());
            expect(',');
            names_.emplace_back(name, table);
        }
    }

    std::optional<std::size_t> find_name(const std::string& name) const {
        for (const auto& [known, table] : names_) {
            if (known == name) {
                return table;
            }
        }
        return std::nullopt;
    }

    // 素の除算のままなら IR にできない．
    const ir::NodePtr& node_of(const Value& v) const {
        if (v.divisor) {
            fail_at(v.slash_offset, kOnlyIdivForm);
        }
        return v.node;
    }

    Value made(ir::NodePtr node, int child_depth) const {
        if (child_depth + 1 > kMaxExpressionDepth) {
            fail("expression is nested too deeply");
        }
        Value v;
        v.node = std::move(node);
        v.depth = child_depth + 1;
        return v;
    }

    Value parse_expr() {
        const Nest nest(*this);
        return parse_cond();
    }

    Value parse_cond() {
        const Value condition = parse_binary(kPrecLt);
        skip_space();
        if (peek() != '?') {
            return condition;
        }
        const ir::NodePtr condition_node = node_of(condition);
        ++pos_;
        const Nest nest(*this);
        const Value if_true = parse_cond();
        const ir::NodePtr true_node = node_of(if_true);
        expect(':');
        const Value if_false = parse_cond();
        return made(ir::cond(condition_node, true_node, node_of(if_false)),
                    std::max({condition.depth, if_true.depth, if_false.depth}));
    }

    std::optional<Operator> peek_operator() {
        skip_space();
        const char next = (pos_ + 1 < text_.size()) ? text_[pos_ + 1] : '\0';
        switch (peek()) {
            case '*':
                return Operator{BinOp::Mul, kPrecMul, 1};
            case '%':
                return Operator{BinOp::Mod, kPrecMul, 1};
            case '/':
                return Operator{BinOp::Div, kPrecMul, 1};
            case '+':
                return Operator{BinOp::Add, kPrecAdd, 1};
            case '-':
                return Operator{BinOp::Sub, kPrecAdd, 1};
            case '<':
                return (next == '<') ? Operator{BinOp::Shl, kPrecShift, 2} : Operator{BinOp::Lt, kPrecLt, 1};
            case '>':
                if (next == '>') {
                    return Operator{BinOp::Shr, kPrecShift, 2};
                }
                return std::nullopt;
            default:
                return std::nullopt;
        }
    }

    // 左結合の二項演算．min_prec 以上の優先順位の演算子だけを取り込む．
    Value parse_binary(int min_prec) {
        Value lhs = parse_primary();
        for (;;) {
            const std::optional<Operator> op = peek_operator();
            if (!op || op->prec < min_prec) {
                return lhs;
            }
            const std::size_t op_offset = pos_;
            const ir::NodePtr a = node_of(lhs);
            pos_ += op->length;
            const Value rhs = parse_binary(op->prec + 1);
            const ir::NodePtr b = node_of(rhs);
            const int depth = std::max(lhs.depth, rhs.depth);
            switch (op->op) {
                case BinOp::Mul:
                    lhs = made(ir::mul(a, b), depth);
                    break;
                case BinOp::Mod:
                    lhs = made(ir::mod(a, b), depth);
                    break;
                case BinOp::Add:
                    lhs = made(ir::add(a, b), depth);
                    break;
                case BinOp::Sub:
                    lhs = made(ir::sub(a, b), depth);
                    break;
                case BinOp::Shl:
                    lhs = made(ir::shl(a, b), depth);
                    break;
                case BinOp::Shr:
                    lhs = made(ir::shr(a, b), depth);
                    break;
                case BinOp::Lt:
                    lhs = made(ir::lt(a, b), depth);
                    break;
                case BinOp::Div:
                    // まだノードにしない．`|0)` で閉じられたら IDiv にする（parse_paren）．
                    lhs = made(a, depth);
                    lhs.divisor = b;
                    lhs.slash_offset = op_offset;
                    break;
            }
        }
    }

    Value parse_primary() {
        skip_space();
        if (at_end()) {
            fail("unexpected end of input");
        }
        const char c = peek();
        if (is_digit(c)) {
            return made(ir::constant(parse_number()), 0);
        }
        if (c == '(') {
            return parse_paren();
        }
        if (c == '"') {
            return parse_index(intern(parse_string()));
        }
        if (is_name_start(c)) {
            const std::size_t start = pos_;
            const std::string name = parse_name();
            if (name == "t") {
                return made(ir::t(), 0);
            }
            if (const auto table = find_name(name)) {
                return parse_index(*table);
            }
            fail_at(start, "unknown name '" + name + "'");
        }
        fail("unexpected " + describe(c));
    }

    // `(-数値)`，`(a/b|0)`，`(式)` のどれか．pos_ は `(` を指していること．
    Value parse_paren() {
        ++pos_;
        skip_space();
        if (peek() == '-') {
            ++pos_;
            skip_space();
            if (!is_digit(peek())) {
                fail("expected a number after '-' (negative numbers must be written as (-1))");
            }
            const double magnitude = parse_number();
            expect(')');
            return made(ir::constant(-magnitude), 0);
        }
        const Value inner = parse_expr();
        skip_space();
        if (peek() == '|') {
            if (!inner.divisor) {
                fail(kOnlyIdivForm);
            }
            ++pos_;
            skip_space();
            const std::size_t zero_offset = pos_;
            if (!is_digit(peek()) || parse_number() != 0.0) {
                fail_at(zero_offset, kOnlyIdivForm);
            }
            expect(')');
            // 深さは素の除算を作った時点で数えてある．
            Value v;
            v.node = ir::idiv(inner.node, inner.divisor);
            v.depth = inner.depth;
            return v;
        }
        const ir::NodePtr node = node_of(inner);
        expect(')');
        Value v;
        v.node = node;
        v.depth = inner.depth;
        return v;
    }

    // テーブルの後ろの `.charCodeAt(i)` か `[i]`．
    Value parse_index(std::size_t table) {
        skip_space();
        char closer = ')';
        if (peek() == '.') {
            ++pos_;
            skip_space();
            const std::size_t start = pos_;
            if (!is_name_start(peek()) || parse_name() != "charCodeAt") {
                fail_at(start, "only .charCodeAt(i) is supported on a string");
            }
            expect('(');
        } else if (peek() == '[') {
            ++pos_;
            closer = ']';
        } else {
            fail("expected '.charCodeAt(' or '[' after a string");
        }
        const Value position = parse_expr();
        const ir::NodePtr position_node = node_of(position);
        expect(closer);
        return made(ir::index(table, position_node), position.depth);
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    int nesting_ = 0;
    std::vector<std::string> tables_;
    std::vector<std::pair<std::string, std::size_t>> names_;
};

}  // namespace

ir::Program parse_expression(std::string_view text) {
    return Parser(text).run();
}

}  // namespace w2b
