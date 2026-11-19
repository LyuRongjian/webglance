/*
 * glsl_eval.cpp —— 受限 GLSL ES 1.0 解释器实现
 *
 * 设计取向：先把“能跑”做对，不做完整 GLSL。
 * 词法/语法 -> 小型 AST -> 逐语句求值。没有字节码，也没有 JIT。
 */
#include "glsl_eval.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mini_ele
{

namespace
{

/* ============================================================ 词法 */

enum class TokKind { End, Ident, Number, Punct };

struct Token
{
    TokKind     kind = TokKind::End;
    std::string text;
    double      number = 0.0;
    int         line   = 1;
};

static bool is_word_char(char c)
{
    return std::isalnum((unsigned char) c) || c == '_';
}

static std::string to_lower(std::string s)
{
    for(char &c : s) c = (char) std::tolower((unsigned char) c);
    return s;
}

struct Lexer
{
    const std::string &src;
    size_t             i = 0;
    int                line = 1;
    std::string        error;

    explicit Lexer(const std::string &s) : src(s) {}

    bool at_end() const { return i >= src.size(); }

    void skip_space()
    {
        while(i < src.size())
        {
            char c = src[i];
            if(c == '\n') { ++line; ++i; continue; }
            if(std::isspace((unsigned char) c)) { ++i; continue; }
            if(c == '/' && i + 1 < src.size() && src[i + 1] == '/')
            {
                i += 2;
                while(i < src.size() && src[i] != '\n') ++i;
                continue;
            }
            if(c == '/' && i + 1 < src.size() && src[i + 1] == '*')
            {
                i += 2;
                while(i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/'))
                {
                    if(src[i] == '\n') ++line;
                    ++i;
                }
                i = (i + 1 < src.size()) ? i + 2 : src.size();
                continue;
            }
            break;
        }
    }

    Token next()
    {
        skip_space();
        Token t;
        t.line = line;
        if(at_end()) { t.kind = TokKind::End; return t; }

        char c = src[i];
        if(std::isalpha((unsigned char) c) || c == '_')
        {
            size_t b = i;
            while(i < src.size() && is_word_char(src[i])) ++i;
            t.kind = TokKind::Ident;
            t.text = src.substr(b, i - b);
            return t;
        }
        if(std::isdigit((unsigned char) c) ||
           (c == '.' && i + 1 < src.size() && std::isdigit((unsigned char) src[i + 1])))
        {
            size_t b = i;
            while(i < src.size() && std::isdigit((unsigned char) src[i])) ++i;
            if(i < src.size() && src[i] == '.')
            {
                ++i;
                while(i < src.size() && std::isdigit((unsigned char) src[i])) ++i;
            }
            if(i < src.size() && (src[i] == 'e' || src[i] == 'E'))
            {
                size_t save = i;
                ++i;
                if(i < src.size() && (src[i] == '+' || src[i] == '-')) ++i;
                if(i < src.size() && std::isdigit((unsigned char) src[i]))
                    while(i < src.size() && std::isdigit((unsigned char) src[i])) ++i;
                else
                    i = save;
            }
            std::string text = src.substr(b, i - b);
            t.kind = TokKind::Number;
            t.text = text;
            t.number = std::strtod(text.c_str(), nullptr);
            if(i < src.size() && (src[i] == 'f' || src[i] == 'F')) ++i; /* 容忍 1.0f */
            return t;
        }

        t.kind = TokKind::Punct;
        if(i + 1 < src.size())
        {
            std::string two = src.substr(i, 2);
            if(two == "==" || two == "!=" || two == "<=" || two == ">=" ||
               two == "&&" || two == "||" || two == "+=" || two == "-=" ||
               two == "*=" || two == "/=" || two == "++" || two == "--")
            {
                t.text = two;
                i += 2;
                return t;
            }
        }
        t.text = std::string(1, c);
        ++i;
        return t;
    }
};

/* ============================================================ AST */

struct Expr;
using ExprPtr = std::shared_ptr<Expr>;

struct Expr
{
    enum Kind { Number, Ident, Unary, Binary, Ternary, Call, Field, Index } kind = Number;
    double   number = 0.0;
    std::string text; /* ident/op/field/function name */
    std::vector<ExprPtr> args;
    int line = 1;
};

struct Stmt;
using StmtPtr = std::shared_ptr<Stmt>;

struct Stmt
{
    enum Kind { Empty, Block, Decl, ExprStmt, Assign, If, For, While, DoWhile, Discard, Return } kind = Empty;
    std::vector<StmtPtr> stmts; /* Block */
    std::string type;           /* Decl */
    std::vector<std::pair<std::string, ExprPtr>> vars;
    ExprPtr expr;               /* If/For/While/DoWhile condition / ExprStmt / Return value */
    ExprPtr lhs;                /* Assign lhs */
    std::string op;             /* Assign op */
    StmtPtr init;               /* For 初始化语句，可为空 */
    ExprPtr incr;               /* For 自增表达式，可为空 */
    StmtPtr then_stmt;          /* If/For/While/DoWhile 主体 */
    StmtPtr else_stmt;
    int line = 1;
};

struct Param
{
    std::string type;
    std::string name;
};

struct FunctionDef
{
    std::string ret_type;
    std::vector<Param> params;
    StmtPtr body;
    int line = 1;
};

struct GlobalDecl
{
    std::string qualifier; /* attribute/uniform/varying/const/空 */
    std::string type;
    std::string name;
    ExprPtr     init;
    int         line = 1;
};

/* ============================================================ 语法 */

static bool is_type_name(const std::string &s)
{
    static const std::set<std::string> names = {
        "void", "float", "int", "bool",
        "vec2", "vec3", "vec4",
        "mat2", "mat3", "mat4",
        "sampler2D"
    };
    return names.count(s) != 0;
}

static bool is_qualifier(const std::string &s)
{
    return s == "attribute" || s == "uniform" || s == "varying" || s == "const";
}

static bool is_precision(const std::string &s)
{
    return s == "lowp" || s == "mediump" || s == "highp" || s == "invariant";
}

static bool is_assign_op(const std::string &s)
{
    return s == "=" || s == "+=" || s == "-=" || s == "*=" || s == "/=";
}

struct Parser
{
    std::vector<Token> tokens;
    size_t             i = 0;
    std::string        error;
    std::vector<GlobalDecl> globals;
    std::unordered_map<std::string, FunctionDef> functions;
    StmtPtr            main_body;
    bool               has_main = false;

    explicit Parser(const std::string &src)
    {
        Lexer lx(src);
        while(true)
        {
            Token t = lx.next();
            if(lx.error.size()) { error = lx.error; return; }
            tokens.push_back(t);
            if(t.kind == TokKind::End) break;
        }
    }

    const Token &cur() const { return tokens[std::min(i, tokens.size() - 1)]; }
    const Token &peek(int n = 1) const
    {
        size_t k = i + (size_t) n;
        if(k >= tokens.size()) return tokens.back();
        return tokens[k];
    }
    bool at_end() const { return cur().kind == TokKind::End; }
    void advance() { if(i + 1 < tokens.size()) ++i; }

    bool accept(const std::string &s)
    {
        if(cur().text == s) { advance(); return true; }
        return false;
    }

    bool expect(const std::string &s, const std::char_traits<char>::char_type *what)
    {
        if(accept(s)) return true;
        error = std::string("期望 ") + s + "，实际是 " + cur().text + (what ? what : "");
        return false;
    }

    ExprPtr make_expr(Expr::Kind k, int line)
    {
        ExprPtr e = std::make_shared<Expr>();
        e->kind = k;
        e->line = line;
        return e;
    }

    StmtPtr make_stmt(Stmt::Kind k, int line)
    {
        StmtPtr s = std::make_shared<Stmt>();
        s->kind = k;
        s->line = line;
        return s;
    }

    bool parse_translation_unit()
    {
        while(!at_end())
        {
            if(!parse_global()) return false;
        }
        if(!has_main)
        {
            error = "shader 缺少 void main()";
            return false;
        }
        return true;
    }

    bool parse_global()
    {
        if(cur().text == "precision")
        {
            while(!at_end() && cur().text != ";") advance();
            return expect(";", " (precision 行)");
        }

        std::string qualifier;
        while(is_qualifier(cur().text)) { qualifier = cur().text; advance(); }
        while(is_precision(cur().text)) advance();

        if(!is_type_name(cur().text))
        {
            error = "全局位置出现未知类型 " + cur().text;
            return false;
        }
        std::string type = cur().text;
        int line = cur().line;
        advance();

        if(cur().kind != TokKind::Ident)
        {
            error = "类型 " + type + " 后缺少名字";
            return false;
        }
        std::string name = cur().text;
        advance();

        if(cur().text == "(")
            return parse_function(type, name, line);

        if(type == "void")
        {
            error = "void 只能用于函数返回类型";
            return false;
        }

        while(true)
        {
            GlobalDecl g;
            g.qualifier = qualifier;
            g.type = type;
            g.name = name;
            g.line = line;
            if(accept("=")) g.init = parse_expression();
            globals.push_back(g);
            if(accept(","))
            {
                if(cur().kind != TokKind::Ident)
                {
                    error = "逗号后缺少变量名";
                    return false;
                }
                name = cur().text;
                advance();
                continue;
            }
            break;
        }
        return expect(";", " (全局声明)");
    }

    bool parse_function(const std::string &type, const std::string &name, int line)
    {
        std::vector<Param> params;
        if(!expect("(", " (函数参数表)")) return false;
        if(!accept(")"))
        {
            while(true)
            {
                bool by_ref = false;
                while(cur().text == "in" || cur().text == "out" || cur().text == "inout" ||
                      cur().text == "const")
                {
                    if(cur().text == "out" || cur().text == "inout") by_ref = true;
                    advance();
                }
                while(is_precision(cur().text)) advance();
                if(cur().text == "void")
                {
                    advance();
                    if(!accept(")"))
                    {
                        error = "void 只能作为空参数表";
                        return false;
                    }
                    break;
                }
                if(!is_type_name(cur().text))
                {
                    error = "函数参数缺少类型";
                    return false;
                }
                Param p;
                p.type = cur().text;
                advance();
                if(cur().kind != TokKind::Ident)
                {
                    error = "函数参数 " + p.type + " 后缺少名字";
                    return false;
                }
                p.name = cur().text;
                advance();
                if(cur().text == "[")
                {
                    error = "受限 GLSL 暂不支持数组参数";
                    return false;
                }
                if(by_ref)
                {
                    error = "受限 GLSL 暂不支持 out/inout 参数";
                    return false;
                }
                params.push_back(p);
                if(accept(")")) break;
                if(!expect(",", " (函数参数分隔)")) return false;
            }
        }

        if(name == "main")
        {
            if(type != "void")
            {
                error = "main() 必须返回 void";
                return false;
            }
            if(!params.empty())
            {
                error = "main() 暂不支持参数";
                return false;
            }
            StmtPtr body = parse_block();
            if(!body) return false;
            main_body = body;
            has_main = true;
            return true;
        }

        if(name == "texture2D" || name == "mix" || name == "clamp" || name == "min" ||
           name == "max" || name == "step" || name == "smoothstep" || name == "length" ||
           name == "normalize" || name == "dot")
        {
            error = "自定义函数不能覆盖内置函数 " + name;
            return false;
        }
        if(functions.count(name))
        {
            error = "函数重复定义 " + name;
            return false;
        }
        FunctionDef f;
        f.ret_type = type;
        f.params = params;
        f.line = line;
        f.body = parse_block();
        if(!f.body) return false;
        functions[name] = f;
        return true;
    }

    StmtPtr parse_statement()
    {
        int line = cur().line;
        if(cur().text == "{") return parse_block();
        if(accept(";")) return make_stmt(Stmt::Empty, line);

        if(cur().text == "if")
        {
            advance();
            if(!expect("(", " (if)")) return nullptr;
            ExprPtr cond = parse_expression();
            if(!cond || !expect(")", " (if)")) return nullptr;
            StmtPtr then_s = parse_statement();
            if(!then_s) return nullptr;
            StmtPtr else_s;
            if(cur().text == "else")
            {
                advance();
                else_s = parse_statement();
                if(!else_s) return nullptr;
            }
            StmtPtr s = make_stmt(Stmt::If, line);
            s->expr = cond;
            s->then_stmt = then_s;
            s->else_stmt = else_s;
            return s;
        }
        if(cur().text == "discard")
        {
            advance();
            if(!expect(";", " (discard)")) return nullptr;
            return make_stmt(Stmt::Discard, line);
        }
        if(cur().text == "return")
        {
            advance();
            StmtPtr s = make_stmt(Stmt::Return, line);
            if(cur().text != ";") s->expr = parse_expression();
            if(!expect(";", " (return)")) return nullptr;
            return s;
        }
        if(cur().text == "for")
        {
            advance();
            if(!expect("(", " (for)")) return nullptr;
            StmtPtr init;
            if(cur().text != ";")
            {
                if(is_type_name(cur().text) || cur().text == "const")
                    init = parse_decl_stmt();
                else
                {
                    ExprPtr e = parse_expression();
                    if(!e || !expect(";", " (for 初始化)")) return nullptr;
                    init = make_stmt(Stmt::ExprStmt, line);
                    init->expr = e;
                }
                if(!init) return nullptr;
            }
            else
            {
                if(!expect(";", " (for 初始化)")) return nullptr;
            }
            ExprPtr cond;
            if(cur().text != ";")
            {
                cond = parse_expression();
                if(!cond) return nullptr;
            }
            if(!expect(";", " (for 条件)")) return nullptr;
            ExprPtr incr;
            if(cur().text != ")")
            {
                incr = parse_expression();
                if(!incr) return nullptr;
            }
            if(!expect(")", " (for)")) return nullptr;
            StmtPtr body = parse_statement();
            if(!body) return nullptr;
            StmtPtr s = make_stmt(Stmt::For, line);
            s->init = init;
            s->expr = cond;
            s->incr = incr;
            s->then_stmt = body;
            return s;
        }
        if(cur().text == "while")
        {
            advance();
            if(!expect("(", " (while)")) return nullptr;
            ExprPtr cond = parse_expression();
            if(!cond || !expect(")", " (while)")) return nullptr;
            StmtPtr body = parse_statement();
            if(!body) return nullptr;
            StmtPtr s = make_stmt(Stmt::While, line);
            s->expr = cond;
            s->then_stmt = body;
            return s;
        }
        if(cur().text == "do")
        {
            advance();
            StmtPtr body = parse_statement();
            if(!body) return nullptr;
            if(!expect("while", " (do-while)")) return nullptr;
            if(!expect("(", " (do-while)")) return nullptr;
            ExprPtr cond = parse_expression();
            if(!cond || !expect(")", " (do-while)")) return nullptr;
            if(!expect(";", " (do-while)")) return nullptr;
            StmtPtr s = make_stmt(Stmt::DoWhile, line);
            s->expr = cond;
            s->then_stmt = body;
            return s;
        }
        if(is_type_name(cur().text) || cur().text == "const")
            return parse_decl_stmt();

        ExprPtr lhs = parse_expression();
        if(!lhs) return nullptr;
        if(is_assign_op(cur().text))
        {
            std::string op = cur().text;
            advance();
            ExprPtr rhs = parse_expression();
            if(!rhs || !expect(";", " (赋值)")) return nullptr;
            StmtPtr s = make_stmt(Stmt::Assign, line);
            s->lhs = lhs;
            s->op = op;
            s->expr = rhs;
            return s;
        }
        if(cur().text == "++" || cur().text == "--")
        {
            error = "受限 GLSL 暂不支持 ++/--";
            return nullptr;
        }
        if(!expect(";", " (表达式语句)")) return nullptr;        StmtPtr s = make_stmt(Stmt::ExprStmt, line);
        s->expr = lhs;
        return s;
    }

    StmtPtr parse_block()
    {
        int line = cur().line;
        if(!expect("{", " (块)")) return nullptr;
        StmtPtr b = make_stmt(Stmt::Block, line);
        while(!at_end() && cur().text != "}")
        {
            StmtPtr s = parse_statement();
            if(!s) return nullptr;
            b->stmts.push_back(s);
        }
        if(!expect("}", " (块结束)")) return nullptr;
        return b;
    }

    StmtPtr parse_decl_stmt()
    {
        int line = cur().line;
        bool is_const = false;
        if(cur().text == "const") { is_const = true; advance(); }
        while(is_precision(cur().text)) advance();
        if(!is_type_name(cur().text))
        {
            error = "局部声明缺少类型";
            return nullptr;
        }
        std::string type = cur().text;
        advance();
        if(type == "void" || type == "sampler2D")
        {
            error = "局部变量不支持类型 " + type;
            return nullptr;
        }

        StmtPtr s = make_stmt(Stmt::Decl, line);
        s->type = type;
        while(true)
        {
            if(cur().kind != TokKind::Ident)
            {
                error = "声明缺少变量名";
                return nullptr;
            }
            std::string name = cur().text;
            advance();
            ExprPtr init;
            if(accept("=")) init = parse_expression();
            if(is_const && !init)
            {
                error = "const 变量 " + name + " 缺少初始化";
                return nullptr;
            }
            s->vars.push_back({name, init});
            if(accept(",")) continue;
            break;
        }
        if(!expect(";", " (声明)")) return nullptr;
        return s;
    }

    ExprPtr parse_expression() { return parse_ternary(); }

    ExprPtr parse_ternary()
    {
        ExprPtr cond = parse_binary(0);
        if(!cond) return nullptr;
        if(accept("?"))
        {
            ExprPtr a = parse_expression();
            if(!a || !expect(":", " (三元表达式)")) return nullptr;
            ExprPtr b = parse_ternary();
            if(!b) return nullptr;
            ExprPtr e = make_expr(Expr::Ternary, cond->line);
            e->args = {cond, a, b};
            return e;
        }
        return cond;
    }

    static int binary_prec(const std::string &op)
    {
        if(op == "||") return 1;
        if(op == "&&") return 2;
        if(op == "==" || op == "!=") return 3;
        if(op == "<" || op == "<=" || op == ">" || op == ">=") return 4;
        if(op == "+" || op == "-") return 5;
        if(op == "*" || op == "/" || op == "%") return 6;
        return 0;
    }

    ExprPtr parse_binary(int min_prec)
    {
        ExprPtr lhs = parse_unary();
        if(!lhs) return nullptr;
        while(true)
        {
            int prec = binary_prec(cur().text);
            if(prec == 0 || prec < min_prec) break;
            std::string op = cur().text;
            int line = cur().line;
            advance();
            ExprPtr rhs = parse_binary(prec + 1);
            if(!rhs) return nullptr;
            ExprPtr e = make_expr(Expr::Binary, line);
            e->text = op;
            e->args = {lhs, rhs};
            lhs = e;
        }
        return lhs;
    }

    ExprPtr parse_unary()
    {
        if(cur().text == "!" || cur().text == "-" || cur().text == "+")
        {
            std::string op = cur().text;
            int line = cur().line;
            advance();
            ExprPtr a = parse_unary();
            if(!a) return nullptr;
            ExprPtr e = make_expr(Expr::Unary, line);
            e->text = op;
            e->args = {a};
            return e;
        }
        if(cur().text == "++" || cur().text == "--")
        {
            std::string op = cur().text;
            int line = cur().line;
            advance();
            ExprPtr a = parse_unary();
            if(!a) return nullptr;
            ExprPtr e = make_expr(Expr::Unary, line);
            e->text = "pre" + op;
            e->args = {a};
            return e;
        }
        return parse_postfix();
    }

    ExprPtr parse_postfix()
    {
        ExprPtr e = parse_primary();
        if(!e) return nullptr;
        while(true)
        {
            if(accept("."))
            {
                if(cur().kind != TokKind::Ident)
                {
                    error = "字段访问后缺少 swizzle";
                    return nullptr;
                }
                ExprPtr f = make_expr(Expr::Field, cur().line);
                f->text = cur().text;
                f->args = {e};
                advance();
                e = f;
                continue;
            }
            if(accept("["))
            {
                ExprPtr idx = parse_expression();
                if(!idx || !expect("]", " (下标)")) return nullptr;
                ExprPtr n = make_expr(Expr::Index, e->line);
                n->args = {e, idx};
                e = n;
                continue;
            }
            if(cur().text == "++" || cur().text == "--")
            {
                std::string op = cur().text;
                int line = cur().line;
                advance();
                ExprPtr u = make_expr(Expr::Unary, line);
                u->text = "post" + op;
                u->args = {e};
                e = u;
                continue;
            }
            break;
        }
        return e;
    }

    ExprPtr parse_primary()
    {
        int line = cur().line;
        if(cur().kind == TokKind::Number)
        {
            ExprPtr e = make_expr(Expr::Number, line);
            e->number = cur().number;
            advance();
            return e;
        }
        if(cur().kind == TokKind::Ident)
        {
            std::string name = cur().text;
            advance();
            if(accept("("))
            {
                ExprPtr e = make_expr(Expr::Call, line);
                e->text = name;
                if(!accept(")"))
                {
                    while(true)
                    {
                        ExprPtr a = parse_expression();
                        if(!a) return nullptr;
                        e->args.push_back(a);
                        if(accept(")")) break;
                        if(!expect(",", " (参数)")) return nullptr;
                    }
                }
                return e;
            }
            ExprPtr e = make_expr(Expr::Ident, line);
            e->text = name;
            return e;
        }
        if(accept("("))
        {
            ExprPtr e = parse_expression();
            if(!e || !expect(")", " (括号)")) return nullptr;
            return e;
        }
        error = "表达式中出现无法理解的符号 " + cur().text;
        return nullptr;
    }
};

/* ============================================================ 值 */

enum class VType
{
    Float, Int, Bool,
    Vec2, Vec3, Vec4,
    Mat2, Mat3, Mat4,
    Sampler
};

static int type_components(VType t)
{
    switch(t)
    {
        case VType::Vec2: return 2;
        case VType::Vec3: return 3;
        case VType::Vec4: return 4;
        case VType::Mat2: return 4;
        case VType::Mat3: return 9;
        case VType::Mat4: return 16;
        default: return 1;
    }
}

static bool type_is_matrix(VType t)
{
    return t == VType::Mat2 || t == VType::Mat3 || t == VType::Mat4;
}

static bool type_is_vector(VType t)
{
    return t == VType::Vec2 || t == VType::Vec3 || t == VType::Vec4;
}

struct Value
{
    VType type = VType::Float;
    float f[16] = {0};
};

static Value make_float(float x)
{
    Value v;
    v.type = VType::Float;
    v.f[0] = x;
    return v;
}

static Value make_int(int x)
{
    Value v;
    v.type = VType::Int;
    v.f[0] = (float) x;
    return v;
}

static Value make_bool(bool b)
{
    Value v;
    v.type = VType::Bool;
    v.f[0] = b ? 1.0f : 0.0f;
    return v;
}

static Value make_vec(int n)
{
    Value v;
    v.type = n == 2 ? VType::Vec2 : n == 3 ? VType::Vec3 : VType::Vec4;
    return v;
}

static Value make_mat(int n)
{
    Value v;
    v.type = n == 2 ? VType::Mat2 : n == 3 ? VType::Mat3 : VType::Mat4;
    if(n == 2) { v.f[0] = 1; v.f[3] = 1; }
    if(n == 3) { v.f[0] = 1; v.f[4] = 1; v.f[8] = 1; }
    if(n == 4) { v.f[0] = 1; v.f[5] = 1; v.f[10] = 1; v.f[15] = 1; }
    return v;
}

static Value make_default(VType t)
{
    Value v;
    v.type = t;
    if(type_is_matrix(t))
    {
        int n = t == VType::Mat2 ? 2 : t == VType::Mat3 ? 3 : 4;
        return make_mat(n);
    }
    return v;
}

static VType type_from_name(const std::string &s)
{
    if(s == "int") return VType::Int;
    if(s == "bool") return VType::Bool;
    if(s == "vec2") return VType::Vec2;
    if(s == "vec3") return VType::Vec3;
    if(s == "vec4") return VType::Vec4;
    if(s == "mat2") return VType::Mat2;
    if(s == "mat3") return VType::Mat3;
    if(s == "mat4") return VType::Mat4;
    if(s == "sampler2D") return VType::Sampler;
    return VType::Float;
}

static bool to_float(const Value &v, float *out)
{
    if(v.type == VType::Float || v.type == VType::Int || v.type == VType::Bool)
    {
        *out = v.f[0];
        return true;
    }
    return false;
}

static bool to_int(const Value &v, int *out)
{
    if(v.type == VType::Float || v.type == VType::Int || v.type == VType::Bool)
    {
        *out = (int) v.f[0];
        return true;
    }
    return false;
}

static bool truthy(const Value &v)
{
    if(v.type == VType::Bool) return v.f[0] != 0.0f;
    if(v.type == VType::Int || v.type == VType::Float) return v.f[0] != 0.0f;
    return false;
}

static Value coerce(const Value &v, VType want)
{
    Value out = make_default(want);
    int want_n = type_components(want);

    if(want == VType::Float)
    {
        float f = 0;
        if(to_float(v, &f)) out.f[0] = f;
        return out;
    }
    if(want == VType::Int)
    {
        int i = 0;
        if(to_int(v, &i)) out.f[0] = (float) i;
        return out;
    }
    if(want == VType::Bool)
    {
        out.f[0] = truthy(v) ? 1.0f : 0.0f;
        return out;
    }
    if(want == VType::Sampler)
    {
        int i = 0;
        if(to_int(v, &i)) out.f[0] = (float) i;
        return out;
    }
    if(type_is_vector(want))
    {
        int n = type_components(v.type);
        if(type_is_vector(v.type) || type_is_matrix(v.type))
        {
            for(int i = 0; i < want_n; ++i) out.f[i] = (i < n) ? v.f[i] : 0.0f;
        }
        else
        {
            float f = 0;
            if(to_float(v, &f)) for(int i = 0; i < want_n; ++i) out.f[i] = f;
        }
        return out;
    }
    if(type_is_matrix(want))
    {
        int n = type_components(v.type);
        if(type_is_matrix(v.type) && v.type == want)
            for(int i = 0; i < n; ++i) out.f[i] = v.f[i];
        return out;
    }
    return out;
}

/* ============================================================ 程序 */

struct Binding
{
    enum Kind { Attribute, Uniform, Varying, ConstVar } kind = Uniform;
    std::string type;
    int         location = -1;
    int         offset   = -1;
    int         floats   = 0;
};

struct StageInfo
{
    std::unordered_map<std::string, Binding> bindings;
    std::vector<std::string>                 const_names;
    std::vector<ExprPtr>                     const_inits;
};

} /* namespace */

struct GlslProgram
{
    std::string error;
    std::string runtime_error;
    StmtPtr     vs_body;
    StmtPtr     fs_body;
    std::unordered_map<std::string, FunctionDef> vs_functions;
    std::unordered_map<std::string, FunctionDef> fs_functions;
    StageInfo   vs_stage;
    StageInfo   fs_stage;
    std::vector<GlslVaryingDesc> varyings;
    int         varying_floats = 0;
    bool        uses_discard = false;
};

namespace
{

/* ============================================================ 编译辅助 */

static const GlslAttrDesc *find_attr_desc(const std::vector<GlslAttrDesc> &attrs, const std::string &name)
{
    for(const GlslAttrDesc &a : attrs)
        if(a.name == name) return &a;
    return nullptr;
}

static const GlslUniformDesc *find_uniform_desc(const std::vector<GlslUniformDesc> &unis, const std::string &name)
{
    for(const GlslUniformDesc &u : unis)
        if(u.name == name) return &u;
    return nullptr;
}

static int varying_count(const std::string &type)
{
    if(type == "float") return 1;
    if(type == "vec2") return 2;
    if(type == "vec3") return 3;
    if(type == "vec4") return 4;
    return 0;
}

static bool validate_call_name(const std::string &name,
                               const std::unordered_map<std::string, FunctionDef> *funcs)
{
    static const std::set<std::string> names = {
        "vec2", "vec3", "vec4",
        "mat2", "mat3", "mat4",
        "float", "int", "bool",
        "texture2D",
        "mix", "clamp", "min", "max", "step", "smoothstep",
        "abs", "sign", "floor", "ceil", "trunc", "round", "fract",
        "dot", "cross", "length", "distance", "normalize", "faceforward",
        "reflect", "refract",
        "pow", "sin", "cos", "tan", "asin", "acos", "atan",
        "sqrt", "inversesqrt", "exp", "exp2", "log", "log2", "mod",
        "radians", "degrees"
    };
    return names.count(name) != 0 || (funcs && funcs->count(name) != 0);
}

static bool validate_expr(const ExprPtr &e,
                          const std::unordered_map<std::string, FunctionDef> *funcs,
                          std::string *error)
{
    if(!e) return true;
    switch(e->kind)
    {
        case Expr::Number:
        case Expr::Ident:
            return true;
        case Expr::Field:
        {
            const std::string &f = e->text;
            if(f.empty() || f.size() > 4)
            {
                *error = "非法 swizzle ." + f;
                return false;
            }
            std::string allowed = "xyzwrgbastpq";
            for(char c : f)
                if(allowed.find(c) == std::string::npos)
                {
                    *error = "非法 swizzle ." + f;
                    return false;
                }
            return validate_expr(e->args[0], funcs, error);
        }
        case Expr::Unary:
        case Expr::Binary:
        case Expr::Ternary:
        case Expr::Index:
            for(const ExprPtr &a : e->args)
                if(!validate_expr(a, funcs, error)) return false;
            return true;
        case Expr::Call:
            if(!validate_call_name(e->text, funcs))
            {
                *error = "受限 GLSL 暂不支持函数 " + e->text;
                return false;
            }
            for(const ExprPtr &a : e->args)
                if(!validate_expr(a, funcs, error)) return false;
            return true;
    }
    return true;
}

static bool validate_stmt(const StmtPtr &s,
                          const std::unordered_map<std::string, FunctionDef> *funcs,
                          std::string *error)
{
    if(!s) return true;
    switch(s->kind)
    {
        case Stmt::Empty:
        case Stmt::Discard:
            return true;
        case Stmt::Block:
            for(const StmtPtr &c : s->stmts)
                if(!validate_stmt(c, funcs, error)) return false;
            return true;
        case Stmt::Decl:
            for(const auto &v : s->vars)
                if(v.second && !validate_expr(v.second, funcs, error)) return false;
            return true;
        case Stmt::ExprStmt:
            return validate_expr(s->expr, funcs, error);
        case Stmt::Assign:
            return validate_expr(s->lhs, funcs, error) && validate_expr(s->expr, funcs, error);
        case Stmt::If:
            return validate_expr(s->expr, funcs, error) &&
                   validate_stmt(s->then_stmt, funcs, error) &&
                   validate_stmt(s->else_stmt, funcs, error);
        case Stmt::For:
            return validate_stmt(s->init, funcs, error) &&
                   (!s->expr || validate_expr(s->expr, funcs, error)) &&
                   (!s->incr || validate_expr(s->incr, funcs, error)) &&
                   validate_stmt(s->then_stmt, funcs, error);
        case Stmt::While:
        case Stmt::DoWhile:
            return validate_expr(s->expr, funcs, error) &&
                   validate_stmt(s->then_stmt, funcs, error);
        case Stmt::Return:
            return !s->expr || validate_expr(s->expr, funcs, error);
    }
    return true;
}

static bool stmt_uses_discard(const StmtPtr &s)
{
    if(!s) return false;
    if(s->kind == Stmt::Discard) return true;
    if(s->kind == Stmt::Block)
    {
        for(const StmtPtr &c : s->stmts)
            if(stmt_uses_discard(c)) return true;
    }
    if(s->kind == Stmt::If)
        return stmt_uses_discard(s->then_stmt) || stmt_uses_discard(s->else_stmt);
    if(s->kind == Stmt::For || s->kind == Stmt::While || s->kind == Stmt::DoWhile)
        return stmt_uses_discard(s->then_stmt);
    return false;
}

static bool bind_stage(const Parser &ps, const std::vector<GlslVaryingDesc> *varyings,
                       const std::vector<GlslAttrDesc> &attrs,
                       const std::vector<GlslUniformDesc> &unis,
                       bool is_vertex, StageInfo *out, std::string *error)
{
    for(const GlobalDecl &g : ps.globals)
    {
        Binding b;
        b.type = g.type;
        if(g.qualifier == "attribute")
        {
            if(!is_vertex)
            {
                *error = "fragment shader 不能声明 attribute " + g.name;
                return false;
            }
            const GlslAttrDesc *a = find_attr_desc(attrs, g.name);
            if(!a)
            {
                *error = "找不到 attribute 布局 " + g.name;
                return false;
            }
            b.kind = Binding::Attribute;
            b.location = a->location;
        }
        else if(g.qualifier == "uniform")
        {
            const GlslUniformDesc *u = find_uniform_desc(unis, g.name);
            if(!u)
            {
                *error = "找不到 uniform 布局 " + g.name;
                return false;
            }
            b.kind = Binding::Uniform;
            b.offset = u->offset;
        }
        else if(g.qualifier == "varying")
        {
            int n = varying_count(g.type);
            if(n == 0)
            {
                *error = "varying " + g.name + " 类型不支持 " + g.type;
                return false;
            }
            bool found = false;
            if(varyings)
            {
                for(const GlslVaryingDesc &v : *varyings)
                    if(v.name == g.name && v.type == g.type)
                    {
                        b.kind = Binding::Varying;
                        b.offset = v.offset;
                        b.floats = v.floats;
                        found = true;
                        break;
                    }
            }
            if(!found)
            {
                *error = "varying " + g.name + " 未在 vertex shader 中声明或类型不一致";
                return false;
            }
        }
        else if(g.qualifier == "const")
        {
            b.kind = Binding::ConstVar;
            out->const_names.push_back(g.name);
            out->const_inits.push_back(g.init);
        }
        else
        {
            *error = "受限 GLSL 不支持无 qualifier 的全局变量 " + g.name;
            return false;
        }
        out->bindings[g.name] = b;
    }
    return true;
}

/* ============================================================ 运行时 */

struct RunCtx
{
    GlslProgram *p = nullptr;
    std::unordered_map<std::string, Value> vars;
    std::vector<std::unordered_map<std::string, Value>> scopes;
    const std::unordered_map<std::string, FunctionDef> *functions = nullptr;
    Value return_value;
    int call_depth = 0;
    const float *uniform_data = nullptr;
    const float *attribs = nullptr;
    const float *varyings_in = nullptr;
    const float *frag_coord = nullptr;
    bool front_facing = true;
    GlslSampleFn sample = nullptr;
    void *sample_user = nullptr;
    bool failed = false;
    bool discarded = false;
    bool returned = false;
    std::string error;
};

static void fail(RunCtx &c, const std::string &msg, int line)
{
    if(c.failed) return;
    c.failed = true;
    std::ostringstream oss;
    oss << "GLSL 运行时：第 " << line << " 行：" << msg;
    c.error = oss.str();
}

static Value *find_var(RunCtx &c, const std::string &name)
{
    for(auto it = c.scopes.rbegin(); it != c.scopes.rend(); ++it)
    {
        auto f = it->find(name);
        if(f != it->end()) return &f->second;
    }
    auto f = c.vars.find(name);
    return f == c.vars.end() ? nullptr : &f->second;
}

static void declare_var(RunCtx &c, const std::string &name, const Value &v)
{
    if(!c.scopes.empty()) c.scopes.back()[name] = v;
    else c.vars[name] = v;
}

static Value uniform_value(const Binding &b, const float *data)
{
    VType t = type_from_name(b.type);
    Value v = make_default(t);
    int n = type_components(t);
    if(!data || b.offset < 0) return v;
    for(int i = 0; i < n; ++i) v.f[i] = data[b.offset + i];
    return v;
}

static Value attribute_value(const Binding &b, const float *attribs)
{
    VType t = type_from_name(b.type);
    Value v = make_default(t);
    int n = type_components(t);
    if(!attribs || b.location < 0) return v;
    for(int i = 0; i < n; ++i) v.f[i] = attribs[b.location * 4 + i];
    return v;
}

static Value varying_value(const Binding &b, const float *input)
{
    VType t = type_from_name(b.type);
    Value v = make_default(t);
    if(!input || b.offset < 0) return v;
    for(int i = 0; i < b.floats; ++i) v.f[i] = input[b.offset + i];
    return v;
}

static void init_globals(RunCtx &c, const StageInfo &stage, bool is_vertex)
{
    for(const auto &kv : stage.bindings)
    {
        const Binding &b = kv.second;
        if(b.kind == Binding::Attribute)
            c.vars[kv.first] = attribute_value(b, c.attribs);
        else if(b.kind == Binding::Uniform)
            c.vars[kv.first] = uniform_value(b, c.uniform_data);
        else if(b.kind == Binding::Varying)
        {
            if(is_vertex) c.vars[kv.first] = make_default(type_from_name(b.type));
            else c.vars[kv.first] = varying_value(b, c.varyings_in);
        }
    }

    /* const 可以引用前面的 const；顺序按源码声明。 */
    for(size_t i = 0; i < stage.const_names.size(); ++i)
        c.vars[stage.const_names[i]] = make_default(type_from_name(
            stage.bindings.at(stage.const_names[i]).type));

    if(is_vertex)
    {
        Value pos = make_vec(4);
        pos.f[0] = 0; pos.f[1] = 0; pos.f[2] = 0; pos.f[3] = 1;
        c.vars["gl_Position"] = pos;
    }
    else
    {
        Value frag = make_vec(4);
        if(c.frag_coord)
            for(int i = 0; i < 4; ++i) frag.f[i] = c.frag_coord[i];
        c.vars["gl_FragCoord"] = frag;
        c.vars["gl_FrontFacing"] = make_bool(c.front_facing);

        Value col = make_vec(4);
        col.f[0] = 0; col.f[1] = 0; col.f[2] = 0; col.f[3] = 1;
        c.vars["gl_FragColor"] = col;
    }
}

static Value eval_expr(const ExprPtr &e, RunCtx &c);

static bool set_lvalue(const ExprPtr &lhs, const Value &rhs, RunCtx &c);

static bool exec_stmt(const StmtPtr &s, RunCtx &c);

static Value call_user_function(const FunctionDef &fn, const ExprPtr &call, RunCtx &c);

static bool init_consts(RunCtx &c, const StageInfo &stage)
{
    for(size_t i = 0; i < stage.const_names.size(); ++i)
    {
        const std::string &name = stage.const_names[i];
        auto bit = stage.bindings.find(name);
        if(bit == stage.bindings.end()) continue;
        VType t = type_from_name(bit->second.type);
        const ExprPtr &init = stage.const_inits[i];
        Value val = init ? coerce(eval_expr(init, c), t) : make_default(t);
        c.vars[name] = val;
        if(c.failed) return false;
    }
    return true;
}


static Value eval_ident(const ExprPtr &e, RunCtx &c)
{
    if(e->text == "true") return make_bool(true);
    if(e->text == "false") return make_bool(false);
    Value *v = find_var(c, e->text);
    if(!v)
    {
        fail(c, "未声明的变量/函数 " + e->text, e->line);
        return make_float(0);
    }
    return *v;
}

static Value vec_from_components(const std::vector<float> &comp, int n)
{
    Value v = make_vec(n);
    for(int i = 0; i < n; ++i) v.f[i] = i < (int) comp.size() ? comp[i] : 0.0f;
    return v;
}

static bool collect_components(const Value &v, std::vector<float> *out, RunCtx &c, int line)
{
    if(type_is_matrix(v.type))
    {
        fail(c, "构造器不能接受矩阵", line);
        return false;
    }
    if(type_is_vector(v.type))
    {
        int n = type_components(v.type);
        for(int i = 0; i < n; ++i) out->push_back(v.f[i]);
        return true;
    }
    out->push_back(v.f[0]);
    return true;
}

static Value eval_construct(const std::string &name, const std::vector<Value> &args, RunCtx &c, int line)
{
    int n = 0;
    if(name == "vec2") n = 2;
    else if(name == "vec3") n = 3;
    else if(name == "vec4") n = 4;
    else if(name == "mat2") n = 2;
    else if(name == "mat3") n = 3;
    else if(name == "mat4") n = 4;
    else if(name == "float") return make_float(args.empty() ? 0.0f : coerce(args[0], VType::Float).f[0]);
    else if(name == "int") return make_int(args.empty() ? 0 : (int) coerce(args[0], VType::Int).f[0]);
    else if(name == "bool") return make_bool(args.empty() ? false : truthy(args[0]));

    if(n == 0) return make_float(0);

    if(name[0] == 'm')
    {
        Value m = make_mat(n);
        if(args.size() == 1 && type_is_matrix(args[0].type) && args[0].type == m.type)
            return args[0];
        if(args.size() == 1 && !type_is_matrix(args[0].type))
        {
            return m; /* matN(float) 对简单场景按单位矩阵处理 */
        }
        std::vector<float> comp;
        for(const Value &v : args)
        {
            if(!collect_components(v, &comp, c, line)) return m;
        }
        int need = n * n;
        if((int) comp.size() >= need)
            for(int i = 0; i < need; ++i) m.f[i] = comp[i];
        return m;
    }

    std::vector<float> comp;
    for(const Value &v : args)
        if(!collect_components(v, &comp, c, line)) return make_vec(n);

    if(comp.size() == 1 && n > 1)
    {
        Value v = make_vec(n);
        for(int i = 0; i < n; ++i) v.f[i] = comp[0];
        return v;
    }
    return vec_from_components(comp, n);
}

static Value mat_vec_mul(const Value &m, const Value &v)
{
    int n = m.type == VType::Mat2 ? 2 : m.type == VType::Mat3 ? 3 : 4;
    Value out = make_vec(n);
    for(int row = 0; row < n; ++row)
    {
        float s = 0;
        for(int col = 0; col < n; ++col)
            s += m.f[col * n + row] * v.f[col];
        out.f[row] = s;
    }
    return out;
}

static Value mat_mat_mul(const Value &a, const Value &b)
{
    int n = a.type == VType::Mat2 ? 2 : a.type == VType::Mat3 ? 3 : 4;
    Value out = make_mat(n);
    for(int col = 0; col < n; ++col)
        for(int row = 0; row < n; ++row)
        {
            float s = 0;
            for(int k = 0; k < n; ++k)
                s += a.f[k * n + row] * b.f[col * n + k];
            out.f[col * n + row] = s;
        }
    return out;
}

static Value vec_mat_mul(const Value &v, const Value &m)
{
    int n = m.type == VType::Mat2 ? 2 : m.type == VType::Mat3 ? 3 : 4;
    Value out = make_vec(n);
    for(int col = 0; col < n; ++col)
    {
        float s = 0;
        for(int row = 0; row < n; ++row)
            s += v.f[row] * m.f[col * n + row];
        out.f[col] = s;
    }
    return out;
}

static Value eval_binary(const std::string &op, const Value &a, const Value &b, RunCtx &c, int line)
{
    if(op == "&&") return make_bool(truthy(a) && truthy(b));
    if(op == "||") return make_bool(truthy(a) || truthy(b));
    if(op == "==" || op == "!=")
    {
        bool equal = true;
        if(type_is_vector(a.type) && type_is_vector(b.type) && a.type == b.type)
        {
            int n = type_components(a.type);
            for(int i = 0; i < n; ++i) if(a.f[i] != b.f[i]) equal = false;
        }
        else
        {
            float x = 0, y = 0;
            if(!to_float(a, &x) || !to_float(b, &y))
            {
                fail(c, "== 两边类型不支持", line);
                return make_bool(false);
            }
            equal = x == y;
        }
        return make_bool(op == "==" ? equal : !equal);
    }
    if(op == "<" || op == "<=" || op == ">" || op == ">=")
    {
        float x = 0, y = 0;
        if(!to_float(a, &x) || !to_float(b, &y))
        {
            fail(c, "比较运算两边必须是标量", line);
            return make_bool(false);
        }
        if(op == "<") return make_bool(x < y);
        if(op == "<=") return make_bool(x <= y);
        if(op == ">") return make_bool(x > y);
        return make_bool(x >= y);
    }

    if(op == "*" && type_is_matrix(a.type) && type_is_vector(b.type))
        return mat_vec_mul(a, b);
    if(op == "*" && type_is_matrix(a.type) && type_is_matrix(b.type) && a.type == b.type)
        return mat_mat_mul(a, b);
    if(op == "*" && type_is_vector(a.type) && type_is_matrix(b.type))
        return vec_mat_mul(a, b);
    if(type_is_matrix(a.type) || type_is_matrix(b.type))
    {
        fail(c, "矩阵只支持 * 运算", line);
        return make_float(0);
    }

    if(type_is_vector(a.type) || type_is_vector(b.type))
    {
        int na = type_components(a.type);
        int nb = type_components(b.type);
        int n = std::max(na, nb);
        if(na != 1 && nb != 1 && na != nb)
        {
            fail(c, "向量长度不一致", line);
            return make_vec(n);
        }
        Value out = make_vec(n);
        for(int i = 0; i < n; ++i)
        {
            float x = (na == 1) ? a.f[0] : a.f[i];
            float y = (nb == 1) ? b.f[0] : b.f[i];
            if(op == "+") out.f[i] = x + y;
            else if(op == "-") out.f[i] = x - y;
            else if(op == "*") out.f[i] = x * y;
            else if(op == "/") out.f[i] = (y == 0.0f) ? 0.0f : x / y;
            else if(op == "%") out.f[i] = std::fmod(x, y);
        }
        return out;
    }

    float x = 0, y = 0;
    if(!to_float(a, &x) || !to_float(b, &y))
    {
        fail(c, "二元运算两边必须是数值", line);
        return make_float(0);
    }
    if(op == "+") return make_float(x + y);
    if(op == "-") return make_float(x - y);
    if(op == "*") return make_float(x * y);
    if(op == "/") return make_float(y == 0.0f ? 0.0f : x / y);
    if(op == "%") return make_float(std::fmod(x, y));
    fail(c, "不支持的运算符 " + op, line);
    return make_float(0);
}

static Value call_user_function(const FunctionDef &fn, const ExprPtr &call, RunCtx &c)
{
    if(c.call_depth >= 32)
    {
        fail(c, "自定义函数递归超过 32 层", call->line);
        return make_default(type_from_name(fn.ret_type));
    }
    if(call->args.size() != fn.params.size())
    {
        fail(c, "函数 " + call->text + " 参数个数不匹配", call->line);
        return make_default(type_from_name(fn.ret_type));
    }

    std::vector<Value> args;
    for(const ExprPtr &a : call->args)
    {
        args.push_back(eval_expr(a, c));
        if(c.failed) return make_default(type_from_name(fn.ret_type));
    }

    ++c.call_depth;
    c.scopes.push_back({});
    for(size_t i = 0; i < fn.params.size(); ++i)
    {
        VType pt = type_from_name(fn.params[i].type);
        declare_var(c, fn.params[i].name, coerce(args[i], pt));
    }

    bool saved_returned = c.returned;
    c.returned = false;
    c.return_value = make_default(type_from_name(fn.ret_type));
    bool ok = exec_stmt(fn.body, c);
    Value result = c.return_value;
    c.returned = saved_returned;
    c.scopes.pop_back();
    --c.call_depth;

    if(!ok || c.failed) return make_default(type_from_name(fn.ret_type));
    if(fn.ret_type == "void") return make_default(VType::Float);
    return coerce(result, type_from_name(fn.ret_type));
}

static Value eval_call(const ExprPtr &e, RunCtx &c)
{
    if(c.functions)
    {
        auto fit = c.functions->find(e->text);
        if(fit != c.functions->end()) return call_user_function(fit->second, e, c);
    }
    if(e->text == "vec2" || e->text == "vec3" || e->text == "vec4" ||
       e->text == "mat2" || e->text == "mat3" || e->text == "mat4" ||
       e->text == "float" || e->text == "int" || e->text == "bool")
    {
        std::vector<Value> args;
        for(const ExprPtr &a : e->args) args.push_back(eval_expr(a, c));
        return eval_construct(e->text, args, c, e->line);
    }

    if(e->text == "texture2D")
    {
        if(e->args.size() < 2)
        {
            fail(c, "texture2D 需要 sampler 和 vec2 参数", e->line);
            return make_vec(4);
        }
        Value samp = eval_expr(e->args[0], c);
        Value uv = eval_expr(e->args[1], c);
        if(samp.type != VType::Sampler || !type_is_vector(uv.type) || type_components(uv.type) < 2)
        {
            fail(c, "texture2D 参数类型错误", e->line);
            return make_vec(4);
        }
        Value out = make_vec(4);
        float rgba[4] = {1, 1, 1, 1};
        if(c.sample) c.sample(c.sample_user, (int) samp.f[0], uv.f[0], uv.f[1], rgba);
        for(int i = 0; i < 4; ++i) out.f[i] = rgba[i];
        return out;
    }

    std::vector<Value> args;
    for(const ExprPtr &a : e->args) args.push_back(eval_expr(a, c));

    auto unary_any = [&](float (*fn)(float)) -> Value {
        if(args.empty())
        {
            fail(c, e->text + " 需要一个参数", e->line);
            return make_float(0);
        }
        if(type_is_matrix(args[0].type))
        {
            fail(c, e->text + " 不支持矩阵", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[0].type))
        {
            Value out = args[0];
            int n = type_components(out.type);
            for(int i = 0; i < n; ++i) out.f[i] = fn(out.f[i]);
            return out;
        }
        float x = 0;
        if(!to_float(args[0], &x))
        {
            fail(c, e->text + " 需要数值参数", e->line);
            return make_float(0);
        }
        return make_float(fn(x));
    };

    auto binary_any = [&](float (*fn)(float, float)) -> Value {
        if(args.size() < 2)
        {
            fail(c, e->text + " 需要两个参数", e->line);
            return make_float(0);
        }
        if(type_is_matrix(args[0].type) || type_is_matrix(args[1].type))
        {
            fail(c, e->text + " 不支持矩阵", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[0].type) || type_is_vector(args[1].type))
        {
            int n = std::max(type_components(args[0].type), type_components(args[1].type));
            Value out = make_vec(n);
            for(int i = 0; i < n; ++i)
            {
                float x = type_components(args[0].type) == 1 ? args[0].f[0] : args[0].f[i];
                float y = type_components(args[1].type) == 1 ? args[1].f[0] : args[1].f[i];
                out.f[i] = fn(x, y);
            }
            return out;
        }
        return make_float(fn(args[0].f[0], args[1].f[0]));
    };

    if(e->text == "abs") return unary_any([](float x) { return std::fabs(x); });
    if(e->text == "sign") return unary_any([](float x) { return (x > 0.0f) ? 1.0f : ((x < 0.0f) ? -1.0f : 0.0f); });
    if(e->text == "floor") return unary_any([](float x) { return std::floor(x); });
    if(e->text == "ceil") return unary_any([](float x) { return std::ceil(x); });
    if(e->text == "trunc") return unary_any([](float x) { return std::trunc(x); });
    if(e->text == "round") return unary_any([](float x) { return std::round(x); });
    if(e->text == "fract") return unary_any([](float x) { return x - std::floor(x); });
    if(e->text == "sin") return unary_any([](float x) { return std::sin(x); });
    if(e->text == "cos") return unary_any([](float x) { return std::cos(x); });
    if(e->text == "tan") return unary_any([](float x) { return std::tan(x); });
    if(e->text == "asin") return unary_any([](float x) { return std::asin(x); });
    if(e->text == "acos") return unary_any([](float x) { return std::acos(x); });
    if(e->text == "atan")
    {
        if(args.size() >= 2) return binary_any([](float y, float x) { return std::atan2(y, x); });
        return unary_any([](float x) { return std::atan(x); });
    }
    if(e->text == "sqrt") return unary_any([](float x) { return std::sqrt(x); });
    if(e->text == "inversesqrt") return unary_any([](float x) { return 1.0f / std::sqrt(x); });
    if(e->text == "exp") return unary_any([](float x) { return std::exp(x); });
    if(e->text == "exp2") return unary_any([](float x) { return std::exp2(x); });
    if(e->text == "log") return unary_any([](float x) { return std::log(x); });
    if(e->text == "log2") return unary_any([](float x) { return std::log2(x); });
    if(e->text == "radians") return unary_any([](float x) { return x * 0.017453292519943295f; });
    if(e->text == "degrees") return unary_any([](float x) { return x * 57.29577951308232f; });

    if(e->text == "mod") return binary_any([](float x, float y) { return std::fmod(x, y); });
    if(e->text == "pow") return binary_any([](float x, float y) { return std::pow(x, y); });

    if(e->text == "min" || e->text == "max")
    {
        if(args.size() < 2)
        {
            fail(c, e->text + " 需要两个参数", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[0].type) || type_is_vector(args[1].type))
        {
            int n = std::max(type_components(args[0].type), type_components(args[1].type));
            Value out = make_vec(n);
            for(int i = 0; i < n; ++i)
            {
                float x = type_components(args[0].type) == 1 ? args[0].f[0] : args[0].f[i];
                float y = type_components(args[1].type) == 1 ? args[1].f[0] : args[1].f[i];
                out.f[i] = e->text == "min" ? std::min(x, y) : std::max(x, y);
            }
            return out;
        }
        return make_float(e->text == "min" ? std::min(args[0].f[0], args[1].f[0])
                                          : std::max(args[0].f[0], args[1].f[0]));
    }

    if(e->text == "clamp")
    {
        if(args.size() < 3)
        {
            fail(c, "clamp 需要三个参数", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[0].type))
        {
            int n = type_components(args[0].type);
            Value out = make_vec(n);
            for(int i = 0; i < n; ++i)
            {
                float x = args[0].f[i];
                float lo = type_components(args[1].type) == 1 ? args[1].f[0] : args[1].f[i];
                float hi = type_components(args[2].type) == 1 ? args[2].f[0] : args[2].f[i];
                out.f[i] = std::min(std::max(x, lo), hi);
            }
            return out;
        }
        float x = args[0].f[0], lo = args[1].f[0], hi = args[2].f[0];
        return make_float(std::min(std::max(x, lo), hi));
    }

    if(e->text == "mix")
    {
        if(args.size() < 3)
        {
            fail(c, "mix 需要三个参数", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[0].type) || type_is_vector(args[1].type))
        {
            int n = std::max(type_components(args[0].type), type_components(args[1].type));
            Value out = make_vec(n);
            for(int i = 0; i < n; ++i)
            {
                float x = type_components(args[0].type) == 1 ? args[0].f[0] : args[0].f[i];
                float y = type_components(args[1].type) == 1 ? args[1].f[0] : args[1].f[i];
                float t = type_components(args[2].type) == 1 ? args[2].f[0] : args[2].f[i];
                out.f[i] = x + (y - x) * t;
            }
            return out;
        }
        float t = args[2].f[0];
        return make_float(args[0].f[0] + (args[1].f[0] - args[0].f[0]) * t);
    }

    if(e->text == "step")
    {
        if(args.size() < 2)
        {
            fail(c, "step 需要两个参数", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[1].type))
        {
            int n = type_components(args[1].type);
            Value out = make_vec(n);
            for(int i = 0; i < n; ++i)
            {
                float edge = type_components(args[0].type) == 1 ? args[0].f[0] : args[0].f[i];
                out.f[i] = args[1].f[i] < edge ? 0.0f : 1.0f;
            }
            return out;
        }
        return make_float(args[1].f[0] < args[0].f[0] ? 0.0f : 1.0f);
    }

    if(e->text == "smoothstep")
    {
        if(args.size() < 3)
        {
            fail(c, "smoothstep 需要三个参数", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[2].type))
        {
            int n = type_components(args[2].type);
            Value out = make_vec(n);
            for(int i = 0; i < n; ++i)
            {
                float lo = type_components(args[0].type) == 1 ? args[0].f[0] : args[0].f[i];
                float hi = type_components(args[1].type) == 1 ? args[1].f[0] : args[1].f[i];
                float x = args[2].f[i];
                float t = (hi == lo) ? 0.0f : std::min(std::max((x - lo) / (hi - lo), 0.0f), 1.0f);
                out.f[i] = t * t * (3.0f - 2.0f * t);
            }
            return out;
        }
        float lo = args[0].f[0], hi = args[1].f[0], x = args[2].f[0];
        float t = (hi == lo) ? 0.0f : std::min(std::max((x - lo) / (hi - lo), 0.0f), 1.0f);
        return make_float(t * t * (3.0f - 2.0f * t));
    }

    if(e->text == "dot")
    {
        if(args.size() < 2 || !type_is_vector(args[0].type) || !type_is_vector(args[1].type))
        {
            fail(c, "dot 需要两个向量", e->line);
            return make_float(0);
        }
        int n = std::min(type_components(args[0].type), type_components(args[1].type));
        float s = 0;
        for(int i = 0; i < n; ++i) s += args[0].f[i] * args[1].f[i];
        return make_float(s);
    }

    if(e->text == "length")
    {
        if(args.empty() || !type_is_vector(args[0].type))
        {
            fail(c, "length 需要一个向量", e->line);
            return make_float(0);
        }
        int n = type_components(args[0].type);
        float s = 0;
        for(int i = 0; i < n; ++i) s += args[0].f[i] * args[0].f[i];
        return make_float(std::sqrt(s));
    }

    if(e->text == "normalize")
    {
        if(args.empty() || !type_is_vector(args[0].type))
        {
            fail(c, "normalize 需要一个向量", e->line);
            return make_vec(4);
        }
        int n = type_components(args[0].type);
        float s = 0;
        for(int i = 0; i < n; ++i) s += args[0].f[i] * args[0].f[i];
        s = std::sqrt(s);
        Value out = make_vec(n);
        if(s != 0) for(int i = 0; i < n; ++i) out.f[i] = args[0].f[i] / s;
        return out;
    }

    if(e->text == "distance")
    {
        if(args.size() < 2)
        {
            fail(c, "distance 需要两个参数", e->line);
            return make_float(0);
        }
        if(type_is_vector(args[0].type) || type_is_vector(args[1].type))
        {
            int n = std::max(type_components(args[0].type), type_components(args[1].type));
            float s = 0;
            for(int i = 0; i < n; ++i)
            {
                float x = type_components(args[0].type) == 1 ? args[0].f[0] : args[0].f[i];
                float y = type_components(args[1].type) == 1 ? args[1].f[0] : args[1].f[i];
                s += (x - y) * (x - y);
            }
            return make_float(std::sqrt(s));
        }
        return make_float(std::fabs(args[0].f[0] - args[1].f[0]));
    }

    if(e->text == "cross")
    {
        if(args.size() < 2 || args[0].type != VType::Vec3 || args[1].type != VType::Vec3)
        {
            fail(c, "cross 需要两个 vec3", e->line);
            return make_vec(3);
        }
        Value out = make_vec(3);
        out.f[0] = args[0].f[1] * args[1].f[2] - args[0].f[2] * args[1].f[1];
        out.f[1] = args[0].f[2] * args[1].f[0] - args[0].f[0] * args[1].f[2];
        out.f[2] = args[0].f[0] * args[1].f[1] - args[0].f[1] * args[1].f[0];
        return out;
    }

    if(e->text == "reflect")
    {
        if(args.size() < 2 || !type_is_vector(args[0].type) || !type_is_vector(args[1].type))
        {
            fail(c, "reflect 需要两个向量", e->line);
            return make_vec(4);
        }
        int n = std::min(type_components(args[0].type), type_components(args[1].type));
        float d = 0;
        for(int i = 0; i < n; ++i) d += args[0].f[i] * args[1].f[i];
        Value out = make_vec(n);
        for(int i = 0; i < n; ++i) out.f[i] = args[0].f[i] - 2.0f * d * args[1].f[i];
        return out;
    }

    if(e->text == "refract")
    {
        if(args.size() < 3 || !type_is_vector(args[0].type) || !type_is_vector(args[1].type))
        {
            fail(c, "refract 需要 I、N、eta", e->line);
            return make_vec(4);
        }
        int n = std::min(type_components(args[0].type), type_components(args[1].type));
        float d = 0;
        for(int i = 0; i < n; ++i) d += args[0].f[i] * args[1].f[i];
        float eta = args[2].f[0];
        float k = 1.0f - eta * eta * (1.0f - d * d);
        Value out = make_vec(n);
        if(k >= 0.0f)
        {
            float t = eta * d + std::sqrt(k);
            for(int i = 0; i < n; ++i) out.f[i] = eta * args[0].f[i] - t * args[1].f[i];
        }
        return out;
    }

    if(e->text == "faceforward")
    {
        if(args.size() < 3 || !type_is_vector(args[0].type) ||
           !type_is_vector(args[1].type) || !type_is_vector(args[2].type))
        {
            fail(c, "faceforward 需要三个向量", e->line);
            return make_vec(4);
        }
        int n = std::min(type_components(args[0].type), type_components(args[1].type));
        n = std::min(n, type_components(args[2].type));
        float d = 0;
        for(int i = 0; i < n; ++i) d += args[2].f[i] * args[1].f[i];
        Value out = make_vec(n);
        for(int i = 0; i < n; ++i)
            out.f[i] = (d < 0.0f) ? args[0].f[i] : -args[0].f[i];
        return out;
    }

    fail(c, "不支持的内置函数 " + e->text, e->line);
    return make_float(0);
}

static Value eval_swizzle(const Value &base, const std::string &field, RunCtx &c, int line)
{
    if(type_is_matrix(base.type))
    {
        fail(c, "矩阵不能直接 swizzle", line);
        return make_float(0);
    }
    int base_n = type_components(base.type);
    if(!type_is_vector(base.type))
    {
        fail(c, "标量不能 swizzle", line);
        return make_float(0);
    }
    int idx[4];
    for(size_t k = 0; k < field.size(); ++k)
    {
        char ch = field[k];
        int p = -1;
        const char *xyzw = "xyzw";
        const char *rgba = "rgba";
        const char *stpq = "stpq";
        for(int j = 0; j < 4; ++j)
        {
            if(ch == xyzw[j]) { p = j; break; }
            if(ch == rgba[j]) { p = j; break; }
            if(ch == stpq[j]) { p = j; break; }
        }
        if(p < 0 || p >= base_n)
        {
            fail(c, "swizzle ." + field + " 超出向量长度", line);
            return make_float(0);
        }
        idx[k] = p;
    }
    int n = (int) field.size();
    if(n == 1) return make_float(base.f[idx[0]]);
    Value out = make_vec(n);
    for(int i = 0; i < n; ++i) out.f[i] = base.f[idx[i]];
    return out;
}

static bool set_lvalue(const ExprPtr &lhs, const Value &rhs, RunCtx &c)
{
    if(lhs->kind == Expr::Ident)
    {
        Value *slot = find_var(c, lhs->text);
        if(!slot)
        {
            fail(c, "赋值目标未声明 " + lhs->text, lhs->line);
            return false;
        }
        *slot = coerce(rhs, slot->type);
        return true;
    }
    if(lhs->kind == Expr::Field && lhs->args[0]->kind == Expr::Ident)
    {
        const std::string &name = lhs->args[0]->text;
        Value *slot = find_var(c, name);
        if(!slot || !type_is_vector(slot->type))
        {
            fail(c, "swizzle 赋值目标非法 " + name, lhs->line);
            return false;
        }
        std::string field = lhs->text;
        int base_n = type_components(slot->type);
        int n = (int) field.size();
        if(n > 4)
        {
            fail(c, "swizzle 赋值长度非法", lhs->line);
            return false;
        }
        int idx[4];
        for(int k = 0; k < n; ++k)
        {
            char ch = field[k];
            int p = -1;
            const char *xyzw = "xyzw";
            const char *rgba = "rgba";
            const char *stpq = "stpq";
            for(int j = 0; j < 4; ++j)
            {
                if(ch == xyzw[j]) { p = j; break; }
                if(ch == rgba[j]) { p = j; break; }
                if(ch == stpq[j]) { p = j; break; }
            }
            if(p < 0 || p >= base_n)
            {
                fail(c, "swizzle 赋值超出向量长度", lhs->line);
                return false;
            }
            idx[k] = p;
        }
        if(n > 1 && type_components(rhs.type) != n)
        {
            fail(c, "swizzle 赋值右边长度不匹配", lhs->line);
            return false;
        }
        for(int k = 0; k < n; ++k)
            slot->f[idx[k]] = (n == 1 && !type_is_vector(rhs.type)) ? rhs.f[0] : rhs.f[k];
        return true;
    }
    if(lhs->kind == Expr::Index && lhs->args[0]->kind == Expr::Ident)
    {
        Value *slot = find_var(c, lhs->args[0]->text);
        if(!slot)
        {
            fail(c, "下标赋值目标未声明", lhs->line);
            return false;
        }
        Value idxv = eval_expr(lhs->args[1], c);
        int idx = 0;
        if(!to_int(idxv, &idx))
        {
            fail(c, "下标必须是整数", lhs->line);
            return false;
        }
        if(type_is_vector(slot->type))
        {
            int n = type_components(slot->type);
            if(idx < 0 || idx >= n)
            {
                fail(c, "向量下标越界", lhs->line);
                return false;
            }
            float x = 0;
            if(!to_float(rhs, &x))
            {
                fail(c, "向量分量赋值需要标量", lhs->line);
                return false;
            }
            slot->f[idx] = x;
            return true;
        }
        fail(c, "不支持这种下标赋值", lhs->line);
        return false;
    }
    fail(c, "暂不支持这种赋值目标", lhs->line);
    return false;
}

static Value eval_expr(const ExprPtr &e, RunCtx &c)
{
    if(!e) return make_float(0);
    switch(e->kind)
    {
        case Expr::Number: return make_float((float) e->number);
        case Expr::Ident: return eval_ident(e, c);
        case Expr::Unary:
        {
            if(e->text == "pre++" || e->text == "pre--" ||
               e->text == "post++" || e->text == "post--")
            {
                Value old = eval_expr(e->args[0], c);
                if(c.failed) return make_float(0);
                float x = 0;
                if(!to_float(old, &x))
                {
                    fail(c, "++/-- 需要标量", e->line);
                    return make_float(0);
                }
                Value next = old;
                next.f[0] = x + ((e->text.find("++") != std::string::npos) ? 1.0f : -1.0f);
                if(!set_lvalue(e->args[0], next, c)) return make_float(0);
                return e->text.rfind("pre", 0) == 0 ? next : old;
            }
            Value a = eval_expr(e->args[0], c);
            if(e->text == "!") return make_bool(!truthy(a));
            if(e->text == "+") return a;
            if(e->text == "-")
            {
                if(type_is_matrix(a.type) || type_is_vector(a.type))
                {
                    int n = type_components(a.type);
                    for(int i = 0; i < n; ++i) a.f[i] = -a.f[i];
                    return a;
                }
                float x = 0;
                if(to_float(a, &x)) return make_float(-x);
                fail(c, "一元 - 需要数值", e->line);
                return make_float(0);
            }
            return a;
        }
        case Expr::Binary:
        {
            Value a = eval_expr(e->args[0], c);
            if(e->text == "&&" && !truthy(a)) return make_bool(false);
            if(e->text == "||" && truthy(a)) return make_bool(true);
            Value b = eval_expr(e->args[1], c);
            return eval_binary(e->text, a, b, c, e->line);
        }
        case Expr::Ternary:
        {
            Value cond = eval_expr(e->args[0], c);
            return truthy(cond) ? eval_expr(e->args[1], c) : eval_expr(e->args[2], c);
        }
        case Expr::Call:
            return eval_call(e, c);
        case Expr::Field:
        {
            Value base = eval_expr(e->args[0], c);
            return eval_swizzle(base, e->text, c, e->line);
        }
        case Expr::Index:
        {
            Value base = eval_expr(e->args[0], c);
            Value idx = eval_expr(e->args[1], c);
            int n = 0;
            if(!to_int(idx, &n))
            {
                fail(c, "下标必须是整数", e->line);
                return make_float(0);
            }
            if(type_is_matrix(base.type))
            {
                int dim = base.type == VType::Mat2 ? 2 : base.type == VType::Mat3 ? 3 : 4;
                if(n < 0 || n >= dim)
                {
                    fail(c, "矩阵下标越界", e->line);
                    return make_vec(dim);
                }
                Value out = make_vec(dim);
                for(int i = 0; i < dim; ++i) out.f[i] = base.f[n * dim + i];
                return out;
            }
            if(type_is_vector(base.type))
            {
                int dim = type_components(base.type);
                if(n < 0 || n >= dim)
                {
                    fail(c, "向量下标越界", e->line);
                    return make_float(0);
                }
                return make_float(base.f[n]);
            }
            fail(c, "不支持这种下标访问", e->line);
            return make_float(0);
        }
    }
    return make_float(0);
}

static bool exec_stmt(const StmtPtr &s, RunCtx &c)
{
    if(!s || c.failed || c.discarded || c.returned) return !c.failed;
    switch(s->kind)
    {
        case Stmt::Empty:
            return true;
        case Stmt::Block:
        {
            c.scopes.push_back({});
            for(const StmtPtr &child : s->stmts)
            {
                if(!exec_stmt(child, c)) { c.scopes.pop_back(); return false; }
                if(c.discarded || c.returned) break;
            }
            c.scopes.pop_back();
            return true;
        }
        case Stmt::Decl:
        {
            VType t = type_from_name(s->type);
            for(const auto &v : s->vars)
            {
                Value val = v.second ? coerce(eval_expr(v.second, c), t) : make_default(t);
                declare_var(c, v.first, val);
            }
            return !c.failed;
        }
        case Stmt::ExprStmt:
            eval_expr(s->expr, c);
            return !c.failed;
        case Stmt::Assign:
        {
            Value rhs = eval_expr(s->expr, c);
            if(c.failed) return false;
            if(s->op != "=")
            {
                Value old = eval_expr(s->lhs, c);
                std::string bop = s->op.substr(0, 1);
                rhs = eval_binary(bop, old, rhs, c, s->line);
                if(c.failed) return false;
            }
            return set_lvalue(s->lhs, rhs, c);
        }
        case Stmt::If:
        {
            Value cond = eval_expr(s->expr, c);
            if(c.failed) return false;
            if(truthy(cond)) return exec_stmt(s->then_stmt, c);
            return exec_stmt(s->else_stmt, c);
        }
        case Stmt::For:
        {
            c.scopes.push_back({});
            bool ok = true;
            int guard = 0;
            if(s->init) ok = exec_stmt(s->init, c);
            while(ok && !c.failed && !c.discarded && !c.returned)
            {
                if(s->expr)
                {
                    Value cond = eval_expr(s->expr, c);
                    if(c.failed) { ok = false; break; }
                    if(!truthy(cond)) break;
                }
                ok = exec_stmt(s->then_stmt, c);
                if(!ok || c.discarded || c.returned) break;
                if(s->incr) eval_expr(s->incr, c);
                if(c.failed) { ok = false; break; }
                if(++guard > 1000000)
                {
                    fail(c, "for 循环超过 1000000 次，疑似死循环", s->line);
                    ok = false;
                    break;
                }
            }
            c.scopes.pop_back();
            return ok && !c.failed;
        }
        case Stmt::While:
        {
            bool ok = true;
            int guard = 0;
            while(ok && !c.failed && !c.discarded && !c.returned)
            {
                Value cond = eval_expr(s->expr, c);
                if(c.failed) { ok = false; break; }
                if(!truthy(cond)) break;
                ok = exec_stmt(s->then_stmt, c);
                if(!ok || c.discarded || c.returned) break;
                if(++guard > 1000000)
                {
                    fail(c, "while 循环超过 1000000 次，疑似死循环", s->line);
                    ok = false;
                    break;
                }
            }
            return ok && !c.failed;
        }
        case Stmt::DoWhile:
        {
            bool ok = true;
            int guard = 0;
            while(ok && !c.failed && !c.discarded && !c.returned)
            {
                ok = exec_stmt(s->then_stmt, c);
                if(!ok || c.discarded || c.returned) break;
                Value cond = eval_expr(s->expr, c);
                if(c.failed) { ok = false; break; }
                if(!truthy(cond)) break;
                if(++guard > 1000000)
                {
                    fail(c, "do-while 循环超过 1000000 次，疑似死循环", s->line);
                    ok = false;
                    break;
                }
            }
            return ok && !c.failed;
        }
        case Stmt::Discard:
            c.discarded = true;
            return true;
        case Stmt::Return:
            c.return_value = s->expr ? eval_expr(s->expr, c) : make_default(VType::Float);
            c.returned = true;
            return !c.failed;
    }
    return true;
}

static void write_varyings(GlslProgram *p, RunCtx &c, float *out)
{
    if(!out) return;
    for(const GlslVaryingDesc &v : p->varyings)
    {
        Value val = make_default(type_from_name(v.type));
        auto it = c.vars.find(v.name);
        if(it != c.vars.end()) val = it->second;
        int n = type_components(type_from_name(v.type));
        for(int i = 0; i < v.floats && i < n; ++i) out[v.offset + i] = val.f[i];
    }
}

} /* namespace */

/* ============================================================ 对外接口 */

GlslProgram *glsl_compile(const std::string &vertex_src,
                          const std::string &fragment_src,
                          const std::vector<GlslAttrDesc> &attrs,
                          const std::vector<GlslUniformDesc> &uniforms,
                          std::vector<GlslVaryingDesc> *out_varyings,
                          std::string *info)
{
    Parser vs(vertex_src);
    if(vs.error.size()) { if(info) *info = "vertex GLSL：" + vs.error; return nullptr; }
    if(!vs.parse_translation_unit())
    {
        if(info) *info = "vertex GLSL：" + vs.error;
        return nullptr;
    }

    Parser fs(fragment_src);
    if(fs.error.size()) { if(info) *info = "fragment GLSL：" + fs.error; return nullptr; }
    if(!fs.parse_translation_unit())
    {
        if(info) *info = "fragment GLSL：" + fs.error;
        return nullptr;
    }

    std::unique_ptr<GlslProgram> p(new GlslProgram());
    p->vs_body = vs.main_body;
    p->fs_body = fs.main_body;
    p->vs_functions = vs.functions;
    p->fs_functions = fs.functions;
    p->uses_discard = stmt_uses_discard(fs.main_body);
    for(const auto &kv : fs.functions)
        if(stmt_uses_discard(kv.second.body)) p->uses_discard = true;

    /* varying 布局：按 vertex 声明顺序分配 float 槽位。 */
    std::vector<GlslVaryingDesc> layout;
    std::unordered_map<std::string, GlslVaryingDesc> vmap;
    int off = 0;
    for(const GlobalDecl &g : vs.globals)
    {
        if(g.qualifier != "varying") continue;
        int n = varying_count(g.type);
        if(n == 0) continue;
        if(vmap.count(g.name))
        {
            if(info) *info = "vertex GLSL：varying 重复声明 " + g.name;
            return nullptr;
        }
        GlslVaryingDesc v;
        v.name = g.name;
        v.type = g.type;
        v.offset = off;
        v.floats = n;
        off += n;
        vmap[g.name] = v;
        layout.push_back(v);
    }
    for(const GlobalDecl &g : fs.globals)
    {
        if(g.qualifier != "varying") continue;
        auto it = vmap.find(g.name);
        if(it == vmap.end())
        {
            if(info) *info = "fragment GLSL：varying " + g.name + " 未在 vertex 中声明";
            return nullptr;
        }
        if(it->second.type != g.type)
        {
            if(info) *info = "fragment GLSL：varying " + g.name + " 类型与 vertex 不一致";
            return nullptr;
        }
    }
    p->varyings = layout;
    p->varying_floats = off;

    std::string err;
    if(!bind_stage(vs, &p->varyings, attrs, uniforms, true, &p->vs_stage, &err))
    {
        if(info) *info = "vertex GLSL：" + err;
        return nullptr;
    }
    if(!bind_stage(fs, &p->varyings, attrs, uniforms, false, &p->fs_stage, &err))
    {
        if(info) *info = "fragment GLSL：" + err;
        return nullptr;
    }

    for(const GlobalDecl &g : vs.globals)
        if(g.qualifier == "const" && g.init && !validate_expr(g.init, &vs.functions, &err))
        {
            if(info) *info = "vertex GLSL：" + err;
            return nullptr;
        }
    for(const GlobalDecl &g : fs.globals)
        if(g.qualifier == "const" && g.init && !validate_expr(g.init, &fs.functions, &err))
        {
            if(info) *info = "fragment GLSL：" + err;
            return nullptr;
        }
    if(!validate_stmt(vs.main_body, &vs.functions, &err))
    {
        if(info) *info = "vertex GLSL：" + err;
        return nullptr;
    }
    if(!validate_stmt(fs.main_body, &fs.functions, &err))
    {
        if(info) *info = "fragment GLSL：" + err;
        return nullptr;
    }
    for(const auto &kv : vs.functions)
        if(!validate_stmt(kv.second.body, &vs.functions, &err))
        {
            if(info) *info = "vertex GLSL 函数 " + kv.first + "：" + err;
            return nullptr;
        }
    for(const auto &kv : fs.functions)
        if(!validate_stmt(kv.second.body, &fs.functions, &err))
        {
            if(info) *info = "fragment GLSL 函数 " + kv.first + "：" + err;
            return nullptr;
        }

    if(out_varyings) *out_varyings = layout;
    return p.release();
}

void glsl_free(GlslProgram *p)
{
    delete p;
}

int glsl_varying_floats(const GlslProgram *p)
{
    return p ? p->varying_floats : 0;
}

int glsl_uses_discard(const GlslProgram *p)
{
    return p && p->uses_discard ? 1 : 0;
}

const char *glsl_last_error(const GlslProgram *p)
{
    if(!p) return "";
    return p->runtime_error.empty() ? p->error.c_str() : p->runtime_error.c_str();
}

int glsl_run_vertex(GlslProgram *p, const float *attribs, const float *uniform_data,
                    float *varyings_out, float out_position[4])
{
    if(!p || !p->vs_body) return 0;
    p->runtime_error.clear();

    RunCtx c;
    c.p = p;
    c.attribs = attribs;
    c.uniform_data = uniform_data;
    c.functions = &p->vs_functions;
    init_globals(c, p->vs_stage, true);
    if(!init_consts(c, p->vs_stage)) return 0;
    if(!exec_stmt(p->vs_body, c)) return 0;

    Value pos = make_vec(4);
    auto it = c.vars.find("gl_Position");
    if(it != c.vars.end()) pos = coerce(it->second, VType::Vec4);
    if(out_position)
    {
        out_position[0] = pos.f[0];
        out_position[1] = pos.f[1];
        out_position[2] = pos.f[2];
        out_position[3] = pos.f[3];
    }
    write_varyings(p, c, varyings_out);
    if(c.failed)
    {
        p->runtime_error = c.error;
        return 0;
    }
    return 1;
}

int glsl_run_fragment(GlslProgram *p, const float *varyings_in, const float *uniform_data,
                      const float frag_coord[4], int front_facing,
                      GlslSampleFn sample, void *sample_user, int *out_discarded,
                      float out_color[4])
{
    if(!p || !p->fs_body) return 0;
    p->runtime_error.clear();

    RunCtx c;
    c.p = p;
    c.varyings_in = varyings_in;
    c.uniform_data = uniform_data;
    c.frag_coord = frag_coord;
    c.front_facing = front_facing != 0;
    c.functions = &p->fs_functions;
    c.sample = sample;
    c.sample_user = sample_user;
    init_globals(c, p->fs_stage, false);
    if(!init_consts(c, p->fs_stage)) return 0;
    if(!exec_stmt(p->fs_body, c)) return 0;

    Value col = make_vec(4);
    auto it = c.vars.find("gl_FragColor");
    if(it != c.vars.end()) col = coerce(it->second, VType::Vec4);
    if(out_color)
    {
        out_color[0] = col.f[0];
        out_color[1] = col.f[1];
        out_color[2] = col.f[2];
        out_color[3] = col.f[3];
    }
    if(out_discarded) *out_discarded = c.discarded ? 1 : 0;
    if(c.failed)
    {
        p->runtime_error = c.error;
        return 0;
    }
    return 1;
}

} /* namespace mini_ele */
