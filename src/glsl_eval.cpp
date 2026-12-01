// Glsl_eval.cpp – Restricted GLSL ES 1.0 Interpreter Implementation
// Design approach: Get"can run"right first, don't make it complete GLSL.
// Lexical/syntactical -> Small AST -> Statement-by-statement evaluation. There is no bytecode, nor is there JIT.
// glsl_eval.cpp —— 受限 GLSL ES 1.0 解释器实现
// 设计取向：先把“能跑”做对，不做完整 GLSL。
// 词法/语法 -> 小型 AST -> 逐语句求值。没有字节码，也没有 JIT。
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
            // Floating-point tolerance is 1.0f
            // 浮点容差为 1.0f
            if(i < src.size() && (src[i] == 'f' || src[i] == 'F')) ++i;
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
    // ident/op/field/function name
    // ident/op/field/函数名称
    std::string text;
    std::vector<ExprPtr> args;
    int line = 1;
    // stage slot of the resolved name; -1 = unresolved
    // 已解决名称的阶段槽; -1 = 未解决
    int slot = -1;
    // resolved user function for Call nodes
    // 调用节点已解析的用户功能
    void *fn = nullptr;
    // GlslBuiltin id when this Call names a builtin
    // 此调用名时的 Glsl Builtin id
    int builtin = -1;
    // index into RunCtx::arrays when this names a uniform array
    // 索引为 RunCtx : 当它命名一个统一的数组时: 阵列
    int array_slot = -1;
    // GlslBinOp id for Binary nodes, resolved at link time
    // 二进制节点的 GlslBinOp id, 在链接时间解析
    int bin = -1;
    // GlslUnOp id for Unary nodes, resolved at link time
    // Unary 节点的 GlslUnOp id, 在链接时间解析
    int un = -1;
    // Field component indices, -1 = needs the slow path
    // 字段组成部分指数, -1 = 需要缓慢路径
    int swz[4] = {-1, -1, -1, -1};
    // flat IR program for this expression, built lazily
    // 此表达式的平面 IR 程序, 以懒散方式构建
    void *ir = nullptr;
    // 0 = not tried, 1 = compiled, -1 = no program
    // 0=未试,1=编译,-1=无程序.
    int   ir_state = 0;
};

struct Stmt;
using StmtPtr = std::shared_ptr<Stmt>;

struct Stmt
{
    enum Kind { Empty, Block, Decl, ExprStmt, Assign, If, For, While, DoWhile, Discard, Return } kind = Empty;
    std::vector<StmtPtr> stmts; /* Block */
    std::string type;           /* Decl */
    std::vector<std::pair<std::string, ExprPtr>> vars;
    // per-declared name, filled at link time
    // 每申报名称, 在链接时间填充
    std::vector<int> var_slots;
    // If/For/While/DoWhile condition / ExprStmt / Return value
    // 如果/为/为/为/为/为/为/为条件/为过期/为返回值
    ExprPtr expr;
    // Assign to the left-hand side
    // 赋值给左值
    ExprPtr lhs;
    // Assign the operator token
    // 赋值给运算符
    std::string op;
    // For initialization statement, can be empty
    // For 初始化语句，可为空
    StmtPtr init;
    // For auto-increment expressions, can be empty
    // For 自增表达式，可为空
    ExprPtr incr;
    // If/For/While/DoWhile Body
    // If/For/While/DoWhile 主体
    StmtPtr then_stmt;
    StmtPtr else_stmt;
    int line = 1;
    // 0 = plain assign, >0 = GlslBinOp id + 1, -1 = unresolved
    // 0 = 纯指定, >0 = GlslBinOp id + 1, -1 = 未解决
    int op_id = 0;
    // compiled straight-line body, see glsl_vm.inc
    // 编译的直线体,见 glsl vm.inc
    void *ir = nullptr;
    int ir_state = 0;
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
    std::vector<int> param_slots;
    StmtPtr body;
    int line = 1;
};

struct GlobalDecl
{
    int         count = 1;
    // Attribute/uniform/varying/const/empty
    // attribute/uniform/varying/const/空
    std::string qualifier;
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
        "sampler2D", "samplerCube"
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

        int count = 1;
        if(cur().text == "[")
        {
            advance();
            if(cur().kind != TokKind::Number) { error = "array size must be a constant integer"; return false; }
            count = (int) std::atoi(cur().text.c_str());
            advance();
            if(!expect("]", " (array decl)")) return false;
            if(count < 1) count = 1;
        }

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
            g.count = count;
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
                count = 1;
                if(cur().text == "[")
                {
                    advance();
                    if(cur().kind != TokKind::Number) { error = "array size must be a constant integer"; return false; }
                    count = (int) std::atoi(cur().text.c_str());
                    advance();
                    if(!expect("]", " (array decl)")) return false;
                    if(count < 1) count = 1;
                }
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
                      cur().text == "const" || cur().text == "varying" ||
                      cur().text == "attribute")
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
    // Deliberately not zero-initialised: every producer writes the lanes its type
    // covers, and the 64-byte memset used to dominate the per-node cost.
    // 故意非零初始化:每个制片人写道其类型
    // 封面,和64字节的memset用来支配每个节点的成本.
    float f[16];
};

// Light view over the argument arena: existing builtin code can keep using
// args[i] / args.size() without allocating a vector per call.
// 参数竞技场上的浅视图:现有内建代码可以继续使用
// args[i] / args. size() 不分配每次呼叫的矢量 。
struct ArgView
{
    const Value *p = nullptr;
    size_t      n = 0;
    const Value &operator[](size_t i) const { return p[i]; }
    size_t size() const { return n; }
    bool empty() const { return n == 0; }
    const Value *begin() const { return p; }
    const Value *end() const { return p + n; }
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
    if(s == "samplerCube") return VType::Sampler;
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

// ---------------------------------------------------------------- fast math
// Approximate + table driven replacements for the transcendental builtins.
// GLSL only promises precision, not bit-exact IEEE semantics, and this raster
// target has no FPU-heavy budget to spare: sin/cos, atan, 2^x and log2 are all
// served from a 256-entry linearly interpolated table, pow is exp2(y*log2(x)),
// mod is x - y*floor(x/y).  sin/cos error stays under ~5e-6, the exponential and
// logarithm family under ~1e-4 relative.  WEBGLANCE_FASTMATH=0 restores libm.
// ——————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————
// 近似+表驱动取代超元内构.
// GLSL 只承诺精度, 而不是比特精确的 IEEE 语义, 还有这个光栅
// 目标没有FPU-重预算可用:sin/cos、atan、2^x和log2都是
// 由256条目线性插值表提供,pow为exp2(y*log2(x)),
// mod是x - y*地板(x/y). sin/cos 错误保留在 ~5e-6 下,指数和
// ~1e-4相对的对数家族. WEBGLANCE FASTMATH=0 恢复自由语.
namespace fm
{
static const int TN = 256;

struct Tabs
{
    float sin_[TN + 1];
    float atan_[TN + 1];
    float exp2_[TN + 1];
    float log1p_[TN + 1];
};

static Tabs make_tabs()
{
    Tabs t;
    for(int k = 0; k <= TN; ++k)
    {
        const double u = (double) k / (double) TN;
        t.sin_[k] = (float) std::sin(6.283185307179586476 * u);
        t.atan_[k] = (float) std::atan(u);
        t.exp2_[k] = (float) std::exp2(u);
        t.log1p_[k] = (float) (std::log(1.0 + u) / 0.6931471805599453094);
    }
    return t;
}

static const Tabs &tabs()
{
    static Tabs t = make_tabs();
    return t;
}

static inline bool on()
{
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("WEBGLANCE_FASTMATH");
        // default on: precision loss allowed
        // 默认值: 允许的精度损失
        v = e ? (std::atoi(e) != 0) : 1;
    }
    return v != 0;
}

static inline float sin_t(float x)
{
    const Tabs &t = tabs();
    // Reduce in cycles, not in table units: one period is TN entries.
    // 周期减少,而不是表格单位:一个时期是TN条目.
    // 1 / 2pi
    // 1 / 2pi 键
    float c = x * 0.15915494309189535f;
    c -= std::floor(c);
    const float u = c * (float) TN;
    const int i = (int) u;
    const float fr = u - (float) i;
    return t.sin_[i] + (t.sin_[i + 1] - t.sin_[i]) * fr;
}

static inline float cos_t(float x) { return sin_t(x + 1.5707963267948966f); }
static inline float tan_t(float x) { return sin_t(x) / cos_t(x); }

static inline float atan_t(float x)
{
    const Tabs &t = tabs();
    const float ax = std::fabs(x);
    const float a = ax <= 1.0f ? ax : 1.0f / ax;
    const float u = a * (float) TN;
    const int i = (int) u;
    const float fr = u - (float) i;
    const float r = t.atan_[i] + (t.atan_[i + 1] - t.atan_[i]) * fr;
    const float base = ax <= 1.0f ? r : (1.5707963267948966f - r);
    return x < 0.0f ? -base : base;
}

static inline float atan2_t(float y, float x)
{
    if(x == 0.0f)
        return y == 0.0f ? 0.0f : (y > 0.0f ? 1.5707963267948966f : -1.5707963267948966f);
    const float r = atan_t(y / x);
    if(x > 0.0f) return r;
    return (y >= 0.0f) ? r + 3.141592653589793f : r - 3.141592653589793f;
}

static inline float asin_t(float x)
{
    if(x >= 1.0f) return 1.5707963267948966f;
    if(x <= -1.0f) return -1.5707963267948966f;
    return atan2_t(x, std::sqrt(1.0f - x * x));
}

static inline float acos_t(float x) { return 1.5707963267948966f - asin_t(x); }

// 1/sqrt from a bit-trick estimate plus two Newton steps (relative error < 4e-5);
// replaces sqrt + divide for normalize/inversesqrt.
// 1/sqrt 来自比特立克估计加上两个牛顿步骤(相对错误 < 4e-5);
// 替换 sqrt + 表示正则/反正方位。
static inline float rsqrt_t(float x)
{
    if(x <= 0.0f) return x == 0.0f ? 3.402823466e+38f : 0.0f;
    union { float f; unsigned u; } c;
    c.f = x;
    c.u = 0x5F3759DFu - (c.u >> 1);
    float y = c.f;
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    return y;
}

static inline float exp2_t(float x)
{
    if(x > 127.0f) return 3.402823466e+38f;
    if(x < -126.0f) return 0.0f;
    const Tabs &t = tabs();
    const float fl = std::floor(x);
    const float u = (x - fl) * (float) TN;
    const int i = (int) u;
    const float fr = u - (float) i;
    const float m = t.exp2_[i] + (t.exp2_[i + 1] - t.exp2_[i]) * fr;
    union { float f; unsigned u; } c;
    c.u = (unsigned) ((int) fl + 127) << 23;
    return m * c.f;
}

static inline float log2_t(float x)
{
    if(x <= 0.0f) return -3.402823466e+38f;
    const Tabs &t = tabs();
    union { float f; unsigned u; } c;
    c.f = x;
    const int e = (int) ((c.u >> 23) & 0xFFu) - 127;
    c.u = (c.u & 0x007FFFFFu) | 0x3F800000u;
    const float m = c.f - 1.0f;
    const float u = m * (float) TN;
    const int i = (int) u;
    const float fr = u - (float) i;
    return (float) e + t.log1p_[i] + (t.log1p_[i + 1] - t.log1p_[i]) * fr;
}

static inline float exp_t(float x) { return exp2_t(x * 1.4426950408889634f); }
static inline float log_t(float x) { return log2_t(x) * 0.6931471805599453f; }

static inline float pow_t(float x, float y)
{
    if(y == 2.0f) return x * x;
    if(y == 1.0f) return x;
    if(y == 0.0f) return 1.0f;
    if(y == 0.5f) return std::sqrt(x);
    return exp2_t(y * log2_t(x));
}

static inline float mod_t(float x, float y)
{
    if(y == 0.0f) return 0.0f;
    return x - y * std::floor(x / y);
}
}
struct Binding
{
    int         slot     = -1;
    int         count    = 1;
    enum Kind { Attribute, Uniform, Varying, ConstVar, GlobalVar } kind = Uniform;
    std::string type;
    int         location = -1;
    int         offset   = -1;
    int         floats   = 0;
};

struct ArrayView
{
    const float *data = nullptr;
    int comps = 0;
    int count = 0;
};

// One pre-baked per-fragment variable write.
// 一个预烤的每片裂变文字.
struct InitOp
{
    enum Kind { Attribute = 0, Uniform = 1, UniformArray = 2, Varying = 3 };
    int   slot     = -1;
    int   kind     = Attribute;
    VType type     = VType::Float;
    int   comps    = 1;
    // floats (varying) or element count (uniform array)
    // 浮点(变化)或元素计数(单数组)
    int   count    = 0;
    int   offset   = 0;
    int   location = 0;
    int   array    = -1;
};

struct ConstVal
{
    int   slot = -1;
    Value val;
};

struct StageInfo
{
    std::unordered_map<std::string, Binding> bindings;
    std::vector<std::string>                 const_names;
    std::vector<ExprPtr>                     const_inits;
    std::vector<std::string>                 global_names;
    std::vector<ExprPtr>                     global_inits;

    // Flat value layout: every name that can hold a value gets a fixed index,
    // so shading a fragment needs no string hashing at all.
    // 平面值布局:每个可以持有一个值的名称都会得到固定索引,
    // 所以,阴影一个碎片 不需要字符串散开。
    int                                  slot_count  = 0;
    int                                  array_count = 0;
    std::unordered_map<std::string, int> slot_of;
    std::unordered_map<std::string, int> array_of;
    std::vector<VType>                   slot_type;
    // Binding kind; minus one means local
    // Binding::Kind，-1 表示局部变量
    std::vector<int>                     slot_kind;
    std::vector<InitOp>                  init_ops;
    std::vector<int>                     const_slots;
    std::vector<int>                     global_slots;
    std::vector<ConstVal>                const_vals;
    bool                                 const_cache_ok = false;
    std::vector<ArrayView>               dummy_arrays;

    // Per-fragment setup: uniform/attribute/constant slots are identical for
    // every sample of a draw, so they are filled once and only the varying-fed
    // ones are refreshed. pf_state: 0 = undecided, 1 = enabled, -1 = plain path.
    // 碎块设置: 统一/属性/固定槽对
    // 每个抽图的样本,所以它们被填满一次,只有不同食物
    // 它们是新鲜的。 pf 状态:0=未确定,1=启用,1=平原路径.
    int                                  pf_state = 0;
    std::vector<InitOp>                  pf_vary_ops;

    // Builtin slots.
    // 建tin槽.
    // gl_Position (VS) / gl_FragColor (FS)
    // gl  postition (VS) / gl  FlagColor (FS) (英语).
    int slot_value_out  = -1;
    int slot_pointsize  = -1;
    int slot_vertexid   = -1;
    int slot_instanceid = -1;
    int slot_fragcoord  = -1;
    int slot_fragdepth  = -1;
    int slot_frontfacing = -1;
    int slot_pointcoord = -1;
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
    // Reused per-draw value slots; keeps the per-fragment path allocation free.
    // 重新使用 per draw 值槽; 保留 per flagment 路径分配 。
    std::vector<Value> vs_scratch;
    std::vector<Value> fs_scratch;
    std::vector<ArrayView> vs_arrays;
    std::vector<ArrayView> fs_arrays;
    bool  uses_fragdepth = false;
    float point_coord[2] = { 0.5f, 0.5f };
    std::vector<Value> vs_args;
    std::vector<Value> fs_args;
    // Draw boundary bookkeeping for the reduced per-fragment setup. Both start
    // equal so that a caller which never announces draws keeps the plain path.
    // 绘制减少的每块碎片设置的边界簿记。 两个开始
    // 相等的,以便一个从未宣布画作的召唤者保持平坦的道路。
    long long fs_draw_epoch = -1;
    long long fs_init_epoch = -1;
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
        "texture2D", "texture", "textureCube",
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

static bool expr_is_named_ident(const ExprPtr &e, const std::string &name)
{
    if (!e) return false;
    if (e->kind == Expr::Ident) return e->text == name;
    if (e->kind == Expr::Field || e->kind == Expr::Index)
        return expr_is_named_ident(e->args.empty() ? ExprPtr() : e->args[0], name);
    return false;
}

static bool expr_assigns_name(const ExprPtr &e, const std::string &name)
{
    if (!e) return false;
    if (e->kind == Expr::Unary &&
        (e->text == "pre++" || e->text == "pre--" || e->text == "post++" || e->text == "post--"))
        return expr_is_named_ident(e->args.empty() ? ExprPtr() : e->args[0], name);
    for (const ExprPtr &a : e->args)
        if (expr_assigns_name(a, name)) return true;
    return false;
}

static bool stmt_assigns_name(const StmtPtr &s, const std::string &name)
{
    if (!s) return false;
    switch (s->kind)
    {
        case Stmt::Block:
            for (const StmtPtr &c : s->stmts)
                if (stmt_assigns_name(c, name)) return true;
            return false;
        case Stmt::Assign:
            if (expr_is_named_ident(s->lhs, name)) return true;
            if (expr_assigns_name(s->lhs, name) || expr_assigns_name(s->expr, name)) return true;
            return false;
        case Stmt::ExprStmt:
            return expr_assigns_name(s->expr, name);
        case Stmt::Decl:
            for (const auto &v : s->vars)
                if (expr_assigns_name(v.second, name)) return true;
            return false;
        case Stmt::If:
            return expr_assigns_name(s->expr, name) ||
                   stmt_assigns_name(s->then_stmt, name) ||
                   stmt_assigns_name(s->else_stmt, name);
        case Stmt::For:
            return stmt_assigns_name(s->init, name) ||
                   expr_assigns_name(s->expr, name) ||
                   expr_assigns_name(s->incr, name) ||
                   stmt_assigns_name(s->then_stmt, name);
        case Stmt::While:
        case Stmt::DoWhile:
            return expr_assigns_name(s->expr, name) || stmt_assigns_name(s->then_stmt, name);
        case Stmt::Return:
            return expr_assigns_name(s->expr, name);
        default:
            return false;
    }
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
            b.count = g.count;
            if(u->size > 1) b.count = u->size;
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
            // Global variables without qualifiers: Initial values are determined in the order of declaration each time main()is entered
            // 无 qualifier 的全局变量：每次 main() 进入时按声明顺序求初值
            b.kind = Binding::GlobalVar;
            out->global_names.push_back(g.name);
            out->global_inits.push_back(g.init);
        }
        out->bindings[g.name] = b;
    }
    return true;
}

/* ============================================================ 运行时 */

static inline void ensure_slot(StageInfo &st, int id)
{
    if ((int) st.slot_type.size() <= id) st.slot_type.resize((size_t) id + 1, VType::Float);
    if ((int) st.slot_kind.size() <= id) st.slot_kind.resize((size_t) id + 1, -1);
}

// Intern a stage-global name (binding / const / global / builtin).
// 实习一个舞台全球名称(装订/const/全球/内置)。
static int stage_slot(StageInfo &st, const std::string &name, VType type)
{
    auto it = st.slot_of.find(name);
    if (it != st.slot_of.end()) return it->second;
    int id = st.slot_count++;
    ensure_slot(st, id);
    st.slot_of[name] = id;
    st.slot_type[(size_t) id] = type;
    return id;
}

// A fresh anonymous slot for a local or a parameter (never name-interned).
// 本地或参数的新的匿名插槽(从未名称中断).
static int fresh_slot(StageInfo &st, VType type)
{
    int id = st.slot_count++;
    ensure_slot(st, id);
    st.slot_type[(size_t) id] = type;
    return id;
}

// Resolve every identifier in one stage to a slot index. GLSL ES forbids
// shadowing across scopes, so name -> slot stays unambiguous.
// 将一个阶段的每个标识符解为槽索引。 GLSL ES 禁止
// 横跨范围进行跟踪,因此名称 - > 位置保持不变。
// Builtin ids, resolved at link time so shading never hashes a name.
// 在连接时解决了 阴影从不模糊一个名字
 enum GlslBuiltin
{
    GLB_unknown = -1,
    GLB_abs = 0,
    GLB_acos = 1,
    GLB_asin = 2,
    GLB_atan = 3,
    GLB_bool = 4,
    GLB_ceil = 5,
    GLB_clamp = 6,
    GLB_cos = 7,
    GLB_cross = 8,
    GLB_degrees = 9,
    GLB_distance = 10,
    GLB_dot = 11,
    GLB_exp = 12,
    GLB_exp2 = 13,
    GLB_faceforward = 14,
    GLB_float = 15,
    GLB_floor = 16,
    GLB_fract = 17,
    GLB_int = 18,
    GLB_inversesqrt = 19,
    GLB_length = 20,
    GLB_log = 21,
    GLB_log2 = 22,
    GLB_mat2 = 23,
    GLB_mat3 = 24,
    GLB_mat4 = 25,
    GLB_max = 26,
    GLB_min = 27,
    GLB_mix = 28,
    GLB_mod = 29,
    GLB_normalize = 30,
    GLB_pow = 31,
    GLB_radians = 32,
    GLB_reflect = 33,
    GLB_refract = 34,
    GLB_round = 35,
    GLB_sign = 36,
    GLB_sin = 37,
    GLB_smoothstep = 38,
    GLB_sqrt = 39,
    GLB_step = 40,
    GLB_tan = 41,
    GLB_texture = 42,
    GLB_texture2D = 43,
    GLB_textureCube = 44,
    GLB_trunc = 45,
    GLB_vec2 = 46,
    GLB_vec3 = 47,
    GLB_vec4 = 48,
};

static int builtin_id_of(const std::string &name)
{
    static const std::unordered_map<std::string, int> tbl = {
        { "abs", 0 },
        { "acos", 1 },
        { "asin", 2 },
        { "atan", 3 },
        { "bool", 4 },
        { "ceil", 5 },
        { "clamp", 6 },
        { "cos", 7 },
        { "cross", 8 },
        { "degrees", 9 },
        { "distance", 10 },
        { "dot", 11 },
        { "exp", 12 },
        { "exp2", 13 },
        { "faceforward", 14 },
        { "float", 15 },
        { "floor", 16 },
        { "fract", 17 },
        { "int", 18 },
        { "inversesqrt", 19 },
        { "length", 20 },
        { "log", 21 },
        { "log2", 22 },
        { "mat2", 23 },
        { "mat3", 24 },
        { "mat4", 25 },
        { "max", 26 },
        { "min", 27 },
        { "mix", 28 },
        { "mod", 29 },
        { "normalize", 30 },
        { "pow", 31 },
        { "radians", 32 },
        { "reflect", 33 },
        { "refract", 34 },
        { "round", 35 },
        { "sign", 36 },
        { "sin", 37 },
        { "smoothstep", 38 },
        { "sqrt", 39 },
        { "step", 40 },
        { "tan", 41 },
        { "texture", 42 },
        { "texture2D", 43 },
        { "textureCube", 44 },
        { "trunc", 45 },
        { "vec2", 46 },
        { "vec3", 47 },
        { "vec4", 48 },
    };
    auto it = tbl.find(name);
    return it == tbl.end() ? GLB_unknown : it->second;
}

// Operator ids: the interpreter used to compare operator strings on every binary
// and unary node, which cost more than the arithmetic itself. They are resolved
// once at link time and the hot path switches on an int.
// 运算符 ID: 用于比较每个二进制上的运算符字符串的解码器
// 和无节点, 它的成本比算术本身。 都解决了
// 一次在链接时间 和热路开关在一个英寸。
enum GlslBinOp
{
    GB_ADD = 0, GB_SUB, GB_MUL, GB_DIV, GB_MOD,
    GB_LT, GB_LE, GB_GT, GB_GE, GB_EQ, GB_NE, GB_AND, GB_OR
};

enum GlslUnOp
{
    GBU_NOT = 0, GBU_POS, GBU_NEG, GBU_PREINC, GBU_PREDEC, GBU_POSTINC, GBU_POSTDEC
};

static int bin_op_of(const std::string &s)
{
    static const char *names[] = { "+", "-", "*", "/", "%", "<", "<=", ">", ">=", "==", "!=", "&&", "||" };
    for(int i = 0; i < 13; ++i) if(s == names[i]) return i;
    return -1;
}

static int un_op_of(const std::string &s)
{
    if(s == "!") return GBU_NOT;
    if(s == "+") return GBU_POS;
    if(s == "-") return GBU_NEG;
    if(s == "pre++") return GBU_PREINC;
    if(s == "pre--") return GBU_PREDEC;
    if(s == "post++") return GBU_POSTINC;
    if(s == "post--") return GBU_POSTDEC;
    return -1;
}

struct SlotBinder
{
    StageInfo *st = nullptr;
    std::unordered_map<std::string, FunctionDef> *funcs = nullptr;
    std::vector<std::unordered_map<std::string, int> > scopes;

    int lookup(const std::string &n) const
    {
        for (auto it = scopes.rbegin(); it != scopes.rend(); ++it)
        {
            auto f = it->find(n);
            if (f != it->end()) return f->second;
        }
        auto g = st->slot_of.find(n);
        return g == st->slot_of.end() ? -1 : g->second;
    }

    void bind_expr(const ExprPtr &e)
    {
        if (!e) return;
        if (e->kind == Expr::Ident)
        {
            int s = lookup(e->text);
            if (s < 0 && e->text == "true") s = -2;
            else if (s < 0 && e->text == "false") s = -3;
            if (s >= 0) e->slot = s;
            else if (s <= -2) e->slot = s;
            auto ai = st->array_of.find(e->text);
            if (ai != st->array_of.end()) e->array_slot = ai->second;
            return;
        }
        if (e->kind == Expr::Call)
        {
            if (funcs)
            {
                auto fit = funcs->find(e->text);
                if (fit != funcs->end()) e->fn = (void *) &fit->second;
            }
            if (!e->fn) e->builtin = builtin_id_of(e->text);
        }
        else if (e->kind == Expr::Binary) e->bin = bin_op_of(e->text);
        else if (e->kind == Expr::Unary) e->un = un_op_of(e->text);
        else if (e->kind == Expr::Field)
        {
            // Pre-decode .xyzw / .rgba / .stpq so the interpreter does not rescan
            // the field name for every fragment.
            // 预解码 .xyzw /.rgba /.stpq 这样解释器就不会重新扫描
            // 每个片段的字段名称。
            int n = 0;
            for(size_t k = 0; k < e->text.size() && n < 4; ++k)
            {
                const char ch = e->text[k];
                const int p = (ch == 'x' || ch == 'r' || ch == 's') ? 0
                            : (ch == 'y' || ch == 'g' || ch == 't') ? 1
                            : (ch == 'z' || ch == 'b' || ch == 'p') ? 2
                            : (ch == 'w' || ch == 'a' || ch == 'q') ? 3 : -1;
                if(p < 0) { n = 0; break; }
                e->swz[n++] = p;
            }
            for(int i = n; i < 4; ++i) e->swz[i] = -1;
            if(n == 0) e->swz[0] = -1;
        }
        for (const ExprPtr &a : e->args) bind_expr(a);
    }

    void bind_block(const StmtPtr &s)
    {
        if (!s) return;
        switch (s->kind)
        {
            case Stmt::Block:
            {
                scopes.push_back(std::unordered_map<std::string, int>());
                for (const StmtPtr &ch : s->stmts) bind_block(ch);
                scopes.pop_back();
                return;
            }
            case Stmt::Decl:
            {
                s->var_slots.assign(s->vars.size(), -1);
                for (size_t i = 0; i < s->vars.size(); ++i)
                {
                    if (s->vars[i].second) bind_expr(s->vars[i].second);
                    int id = fresh_slot(*st, type_from_name(s->type));
                    if (!scopes.empty()) scopes.back()[s->vars[i].first] = id;
                    s->var_slots[i] = id;
                }
                return;
            }
            case Stmt::ExprStmt:
                bind_expr(s->expr);
                return;
            case Stmt::Assign:
                bind_expr(s->lhs);
                bind_expr(s->expr);
                if(s->op != "=" && s->op.size() == 2)
                {
                    int bop = bin_op_of(s->op.substr(0, 1));
                    s->op_id = bop >= 0 ? bop + 1 : -1;
                }
                else if(s->op != "=") s->op_id = -1;
                return;
            case Stmt::If:
                bind_expr(s->expr);
                bind_block(s->then_stmt);
                bind_block(s->else_stmt);
                return;
            case Stmt::For:
            {
                scopes.push_back(std::unordered_map<std::string, int>());
                bind_block(s->init);
                bind_expr(s->expr);
                bind_expr(s->incr);
                bind_block(s->then_stmt);
                scopes.pop_back();
                return;
            }
            case Stmt::While:
            case Stmt::DoWhile:
                bind_expr(s->expr);
                bind_block(s->then_stmt);
                return;
            case Stmt::Return:
                bind_expr(s->expr);
                return;
            default:
                return;
        }
    }
};

static void assign_stage_slots(StageInfo *st, const StmtPtr &main_body,
                               std::unordered_map<std::string, FunctionDef> *funcs,
                               bool is_vertex)
{
    for (auto &kv : st->bindings)
    {
        Binding &b = kv.second;
        b.slot = stage_slot(*st, kv.first, type_from_name(b.type));
        if ((int) st->slot_kind.size() > b.slot) st->slot_kind[(size_t) b.slot] = (int) b.kind;
        if (b.kind == Binding::Uniform && b.count > 1 &&
            st->array_of.find(kv.first) == st->array_of.end())
            st->array_of[kv.first] = st->array_count++;
    }

    for (size_t i = 0; i < st->const_names.size(); ++i)
    {
        auto bit = st->bindings.find(st->const_names[i]);
        if (bit == st->bindings.end()) continue;
        st->const_slots.push_back(stage_slot(*st, st->const_names[i],
                                             type_from_name(bit->second.type)));
    }
    for (size_t i = 0; i < st->global_names.size(); ++i)
    {
        auto bit = st->bindings.find(st->global_names[i]);
        if (bit == st->bindings.end()) continue;
        st->global_slots.push_back(stage_slot(*st, st->global_names[i],
                                              type_from_name(bit->second.type)));
    }

    for (const auto &kv : st->bindings)
    {
        const Binding &b = kv.second;
        if (b.kind != Binding::Attribute && b.kind != Binding::Uniform &&
            b.kind != Binding::Varying) continue;
        InitOp op;
        op.slot     = b.slot;
        op.type     = type_from_name(b.type);
        op.comps    = type_components(op.type);
        op.offset   = b.offset;
        op.location = b.location;
        if (b.kind == Binding::Attribute) op.kind = InitOp::Attribute;
        else if (b.kind == Binding::Varying)
        {
            op.kind  = InitOp::Varying;
            op.count = b.floats;
        }
        else if (b.count > 1)
        {
            op.kind  = InitOp::UniformArray;
            op.count = b.count;
            auto ai  = st->array_of.find(kv.first);
            op.array = ai == st->array_of.end() ? -1 : ai->second;
        }
        else op.kind = InitOp::Uniform;
        st->init_ops.push_back(op);
    }

    if (is_vertex)
    {
        st->slot_value_out  = stage_slot(*st, "gl_Position", VType::Vec4);
        st->slot_pointsize  = stage_slot(*st, "gl_PointSize", VType::Float);
        st->slot_vertexid   = stage_slot(*st, "gl_VertexID", VType::Int);
        st->slot_instanceid = stage_slot(*st, "gl_InstanceID", VType::Int);
    }
    else
    {
        st->slot_value_out   = stage_slot(*st, "gl_FragColor", VType::Vec4);
        st->slot_fragcoord   = stage_slot(*st, "gl_FragCoord", VType::Vec4);
        st->slot_fragdepth   = stage_slot(*st, "gl_FragDepth", VType::Float);
        st->slot_frontfacing = stage_slot(*st, "gl_FrontFacing", VType::Bool);
        st->slot_pointcoord  = stage_slot(*st, "gl_PointCoord", VType::Vec2);
    }

    SlotBinder sb;
    sb.st = st;
    sb.funcs = funcs;
    for (size_t i = 0; i < st->const_inits.size(); ++i) sb.bind_expr(st->const_inits[i]);
    for (size_t i = 0; i < st->global_inits.size(); ++i) sb.bind_expr(st->global_inits[i]);

    sb.scopes.push_back(std::unordered_map<std::string, int>());
    for (auto &kv : *funcs)
    {
        FunctionDef &fn = kv.second;
        sb.scopes.push_back(std::unordered_map<std::string, int>());
        fn.param_slots.assign(fn.params.size(), -1);
        for (size_t i = 0; i < fn.params.size(); ++i)
        {
            int id = fresh_slot(*st, type_from_name(fn.params[i].type));
            fn.param_slots[i] = id;
            sb.scopes.back()[fn.params[i].name] = id;
        }
        sb.bind_block(fn.body);
        sb.scopes.pop_back();
    }
    sb.scopes.pop_back();

    sb.bind_block(main_body);
}
struct RunCtx
{
    std::vector<ArrayView> *arrays = nullptr;
    std::vector<Value> *slots = nullptr;
    // argument scratch, one push stack per context
    // 参数抓取, 每个上下文一个推堆
    std::vector<Value> *argarena = nullptr;
    int argsp = 0;
    GlslProgram *p = nullptr;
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
    GlslSampleCubeFn sample_cube = nullptr;
    void *sample_cube_user = nullptr;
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

static inline Value *slot_at(RunCtx &c, int slot)
{
    if (!c.slots || slot < 0 || slot >= (int) c.slots->size()) return nullptr;
    return &(*c.slots)[(size_t) slot];
}

static inline VType slot_type_of(const StageInfo &st, int slot)
{
    if (slot < 0 || slot >= (int) st.slot_type.size()) return VType::Float;
    return st.slot_type[(size_t) slot];
}

static Value eval_expr(const ExprPtr &e, RunCtx &c);
static bool set_lvalue(const ExprPtr &lhs, const Value &rhs, RunCtx &c);
static bool exec_stmt(const StmtPtr &s, RunCtx &c);
// Flat IR fast path for expression evaluation (see glsl_vm.inc).
// 表达式评价的平面IR快速路径(参见glsl vm.inc).
static bool ir_eval_into(const ExprPtr &e, RunCtx &c, Value *out);
static Value call_user_function(const FunctionDef &fn, const ExprPtr &call, RunCtx &c);

static bool init_globals(RunCtx &c, StageInfo &st, bool is_vertex, bool lite = false)
{
    std::vector<ArrayView> *avs = c.arrays ? c.arrays : &st.dummy_arrays;

    if (!lite)
    for (const InitOp &op : st.init_ops)
    {
        if (op.kind == InitOp::UniformArray)
        {
            if (op.array < 0 || op.array >= (int) avs->size()) continue;
            ArrayView &av = (*avs)[(size_t) op.array];
            av.comps = op.comps;
            av.count = op.count;
            av.data  = (c.uniform_data && op.offset >= 0) ? c.uniform_data + op.offset : nullptr;
            continue;
        }
        Value *dst = slot_at(c, op.slot);
        if (!dst) continue;
        Value v = make_default(op.type);
        if (op.kind == InitOp::Attribute)
        {
            if (c.attribs && op.location >= 0)
                for (int i = 0; i < op.comps; ++i) v.f[i] = c.attribs[op.location * 4 + i];
        }
        else if (op.kind == InitOp::Uniform)
        {
            if (c.uniform_data && op.offset >= 0)
                for (int i = 0; i < op.comps; ++i) v.f[i] = c.uniform_data[op.offset + i];
        }
        else if (op.kind == InitOp::Varying && !is_vertex)
        {
            if (c.varyings_in && op.offset >= 0)
                for (int i = 0; i < op.count && i < 16; ++i) v.f[i] = c.varyings_in[op.offset + i];
        }
        *dst = v;
    }
    else
    {
        // Reduced path: only the varyings change from one sample to the next.
        // Written straight into the slot: copying a whole Value through a
        // temporary costs more than the four lanes that actually get filled.
        // 减少路径:只有从一个样本到下一个样本的不同.
        // 直接写入槽中:通过一个值复制整个值
        // 临时费用比实际填满的四车道还要多。
        for (const InitOp &op : st.pf_vary_ops)
        {
            Value *dst = slot_at(c, op.slot);
            if (!dst || !c.varyings_in || op.offset < 0) continue;
            dst->type = op.type;
            for (int i = 0; i < op.count && i < 16; ++i) dst->f[i] = c.varyings_in[op.offset + i];
        }
    }

    // const is loop invariant: evaluated once at link, copied here.
    // Const是循环无变量:一次在链接中评价,复制到这里.
    if (lite)
    {
        // nothing: const slots are filled on the full pass of the same draw
        // 空空: 空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空空
    }
    else if (st.const_cache_ok)
    {
        for (const ConstVal &cv : st.const_vals)
        {
            Value *dst = slot_at(c, cv.slot);
            if (dst) *dst = cv.val;
        }
    }
    else
    {
        for (size_t i = 0; i < st.const_slots.size() && i < st.const_inits.size(); ++i)
        {
            int slot = st.const_slots[i];
            Value *dst = slot_at(c, slot);
            if (!dst) continue;
            VType t = slot_type_of(st, slot);
            const ExprPtr &init = st.const_inits[i];
            *dst = init ? coerce(eval_expr(init, c), t) : make_default(t);
            if (c.failed) return false;
        }
    }

    // plain globals may read uniforms, so they are re-evaluated every call
    // 平面全局可能读到制服,所以每一次通话都要重新评价
    for (size_t i = 0; i < st.global_slots.size() && i < st.global_inits.size(); ++i)
    {
        int slot = st.global_slots[i];
        Value *dst = slot_at(c, slot);
        if (!dst) continue;
        VType t = slot_type_of(st, slot);
        const ExprPtr &init = st.global_inits[i];
        *dst = init ? coerce(eval_expr(init, c), t) : make_default(t);
        if (c.failed) return false;
    }

    if (is_vertex)
    {
        if (Value *dst = slot_at(c, st.slot_value_out))
        {
            Value pos = make_vec(4);
            pos.f[3] = 1.0f;
            *dst = pos;
        }
        if (Value *dst = slot_at(c, st.slot_pointsize)) *dst = make_float(1.0f);
        if (Value *dst = slot_at(c, st.slot_vertexid)) *dst = make_float(0.0f);
        if (Value *dst = slot_at(c, st.slot_instanceid)) *dst = make_float(0.0f);
    }
    else
    {
        Value frag = make_vec(4);
        if (c.frag_coord)
            for (int i = 0; i < 4; ++i) frag.f[i] = c.frag_coord[i];
        if (Value *dst = slot_at(c, st.slot_fragcoord))
        {
            // Same lanes, without staging a whole Value through a temporary.
            // 相同的车道,没有通过一个临时的值。
            dst->type = VType::Vec4;
            for (int i = 0; i < 4; ++i) dst->f[i] = frag.f[i];
        }
        if (Value *dst = slot_at(c, st.slot_fragdepth)) *dst = make_float(frag.f[2]);
        if (Value *dst = slot_at(c, st.slot_frontfacing)) *dst = make_bool(c.front_facing);
        if (Value *dst = slot_at(c, st.slot_pointcoord))
        {
            Value pc = make_vec(2);
            pc.f[0] = c.p ? c.p->point_coord[0] : 0.5f;
            pc.f[1] = c.p ? c.p->point_coord[1] : 0.5f;
            *dst = pc;
        }
        if (Value *dst = slot_at(c, st.slot_value_out))
        {
            dst->type = VType::Vec4;
            dst->f[0] = 0.0f; dst->f[1] = 0.0f; dst->f[2] = 0.0f; dst->f[3] = 1.0f;
        }
    }
    return !c.failed;
}

// Evaluate const initializers once, at link time. A const that reads a uniform,
// attribute or varying is not a constant expression, so caching is skipped and
// the interpreter falls back to the per-fragment path.
// 在链接时间评估一次康斯特初始化器 。 一个读着制服的康斯特
// 属性或变量不是常态表达式,所以缓存被跳过,
// 解释器返回到分解路径。
static bool expr_reads_stage_input(const ExprPtr &e, const StageInfo &st)
{
    if (!e) return false;
    if (e->kind == Expr::Ident)
    {
        int slot = e->slot;
        if (slot >= 0 && slot < (int) st.slot_kind.size())
        {
            int k = st.slot_kind[(size_t) slot];
            if (k == (int) Binding::Uniform || k == (int) Binding::Attribute ||
                k == (int) Binding::Varying) return true;
        }
        return false;
    }
    for (const ExprPtr &a : e->args)
        if (expr_reads_stage_input(a, st)) return true;
    return false;
}

static void cache_const_values(StageInfo &st)
{
    st.const_cache_ok = false;
    st.const_vals.clear();
    if (st.const_slots.empty())
    {
        st.const_cache_ok = true;
        return;
    }
    for (size_t i = 0; i < st.const_inits.size(); ++i)
        if (expr_reads_stage_input(st.const_inits[i], st)) return;

    std::vector<Value> buf((size_t) (st.slot_count > 0 ? st.slot_count : 1));
    RunCtx c;
    c.slots = &buf;
    std::vector<ArrayView> abuf((size_t) (st.array_count > 0 ? st.array_count : 1));
    std::vector<Value> cbuf(128);
    c.arrays = &abuf;
    c.argarena = &cbuf;
    for (size_t i = 0; i < st.const_slots.size(); ++i)
    {
        int slot = st.const_slots[i];
        Value *dst = slot_at(c, slot);
        if (!dst) return;
        VType t = slot_type_of(st, slot);
        const ExprPtr &init = i < st.const_inits.size() ? st.const_inits[i] : ExprPtr();
        *dst = init ? coerce(eval_expr(init, c), t) : make_default(t);
        if (c.failed) return;
        ConstVal cv;
        cv.slot = slot;
        cv.val  = *dst;
        st.const_vals.push_back(cv);
    }
    st.const_cache_ok = true;
}
static Value eval_ident(const ExprPtr &e, RunCtx &c)
{
    if (e->slot == -2) return make_bool(true);
    if (e->slot == -3) return make_bool(false);
    if (e->slot < 0 && e->text == "true") return make_bool(true);
    if (e->slot < 0 && e->text == "false") return make_bool(false);
    if (e->array_slot >= 0)
    {
        fail(c, "uniform array " + e->text + " needs a subscript", e->line);
        return make_float(0);
    }
    Value *v = slot_at(c, e->slot);
    if (!v)
    {
        fail(c, "undeclared identifier " + e->text, e->line);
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

static Value eval_construct(const std::string &name, const ArgView &args, RunCtx &c, int line)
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
            // MatN(float) Processes simple scenes using an identity matrix.
            // matN(float) 对简单场景按单位矩阵处理
            return m;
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


// Same semantics as eval_binary, but the operator arrives as an id so the common
// arithmetic paths skip the chain of string comparisons on every node.
// 语义与 eval  binary 相同, 但操作员会像 id 一样 到达, 所以是常见的
// 计算路径跳过每个节点的字符串比较链。
static Value eval_binary_fast(int op, const Value &a, const Value &b, RunCtx &c, int line,
                              const std::string &text)
{
    if(type_is_matrix(a.type) || type_is_matrix(b.type)) return eval_binary(text, a, b, c, line);
    if(op == GB_EQ || op == GB_NE) return eval_binary(text, a, b, c, line);
    if(op >= GB_LT && op <= GB_GE)
    {
        float x = 0, y = 0;
        if(!to_float(a, &x) || !to_float(b, &y)) return eval_binary(text, a, b, c, line);
        if(op == GB_LT) return make_bool(x < y);
        if(op == GB_LE) return make_bool(x <= y);
        if(op == GB_GT) return make_bool(x > y);
        return make_bool(x >= y);
    }
    if(type_is_vector(a.type) || type_is_vector(b.type))
    {
        const int na = type_components(a.type);
        const int nb = type_components(b.type);
        if(na != 1 && nb != 1 && na != nb) return eval_binary(text, a, b, c, line);
        const int n = na > nb ? na : nb;
        Value out = make_vec(n);
        if(na == nb)
        {
            switch(op)
            {
                case GB_ADD: for(int i = 0; i < n; ++i) out.f[i] = a.f[i] + b.f[i]; return out;
                case GB_SUB: for(int i = 0; i < n; ++i) out.f[i] = a.f[i] - b.f[i]; return out;
                case GB_MUL: for(int i = 0; i < n; ++i) out.f[i] = a.f[i] * b.f[i]; return out;
                case GB_DIV:
                    for(int i = 0; i < n; ++i)
                    {
                        const float y = b.f[i];
                        out.f[i] = (y == 0.0f) ? 0.0f : a.f[i] / y;
                    }
                    return out;
                case GB_MOD:
                    for(int i = 0; i < n; ++i) out.f[i] = fm::mod_t(a.f[i], b.f[i]);
                    return out;
                default: return eval_binary(text, a, b, c, line);
            }
        }
        if(na == 1)
        {
            const float x = a.f[0];
            switch(op)
            {
                case GB_ADD: for(int i = 0; i < n; ++i) out.f[i] = x + b.f[i]; return out;
                case GB_SUB: for(int i = 0; i < n; ++i) out.f[i] = x - b.f[i]; return out;
                case GB_MUL: for(int i = 0; i < n; ++i) out.f[i] = x * b.f[i]; return out;
                case GB_DIV:
                    for(int i = 0; i < n; ++i)
                    {
                        const float y = b.f[i];
                        out.f[i] = (y == 0.0f) ? 0.0f : x / y;
                    }
                    return out;
                case GB_MOD:
                    for(int i = 0; i < n; ++i) out.f[i] = fm::mod_t(x, b.f[i]);
                    return out;
                default: return eval_binary(text, a, b, c, line);
            }
        }
        const float y = b.f[0];
        switch(op)
        {
            case GB_ADD: for(int i = 0; i < n; ++i) out.f[i] = a.f[i] + y; return out;
            case GB_SUB: for(int i = 0; i < n; ++i) out.f[i] = a.f[i] - y; return out;
            case GB_MUL: for(int i = 0; i < n; ++i) out.f[i] = a.f[i] * y; return out;
            case GB_DIV:
                for(int i = 0; i < n; ++i) out.f[i] = (y == 0.0f) ? 0.0f : a.f[i] / y;
                return out;
            case GB_MOD:
                for(int i = 0; i < n; ++i) out.f[i] = fm::mod_t(a.f[i], y);
                return out;
            default: return eval_binary(text, a, b, c, line);
        }
    }
    const float x = a.f[0], y = b.f[0];
    switch(op)
    {
        case GB_ADD: return make_float(x + y);
        case GB_SUB: return make_float(x - y);
        case GB_MUL: return make_float(x * y);
        case GB_DIV: return make_float(y == 0.0f ? 0.0f : x / y);
        case GB_MOD: return make_float(fm::mod_t(x, y));
        default: return eval_binary(text, a, b, c, line);
    }
}
struct ArgPop
{
    RunCtx &c;
    int saved;
    explicit ArgPop(RunCtx &cc) : c(cc), saved(cc.argsp) {}
    ~ArgPop() { c.argsp = saved; }
};

static ArgView collect_args(const ExprPtr &e, RunCtx &c)
{
    size_t n = e->args.size();
    int base = c.argsp;
    if (!c.argarena)
    {
        c.argarena = new std::vector<Value>();
        c.argarena->reserve(64);
    }
    c.argsp += (int) n;
    if ((int) c.argarena->size() < c.argsp) c.argarena->resize((size_t) c.argsp + 16);
    for (size_t i = 0; i < n; ++i)
    {
        (*c.argarena)[(size_t) base + i] = eval_expr(e->args[i], c);
        if (c.failed) break;
    }
    ArgView v;
    v.p = c.argarena->data() + base;
    v.n = n;
    return v;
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

    ArgPop ap(c);
    ArgView args = collect_args(call, c);
    if(c.failed) return make_default(type_from_name(fn.ret_type));

    ++c.call_depth;
    for(size_t i = 0; i < fn.params.size(); ++i)
    {
        VType pt = type_from_name(fn.params[i].type);
        int slot = i < fn.param_slots.size() ? fn.param_slots[i] : -1;
        Value *dst = slot_at(c, slot);
        if(!dst)
        {
            --c.call_depth;
            fail(c, "missing parameter slot in " + call->text, call->line);
            return make_default(type_from_name(fn.ret_type));
        }
        *dst = coerce(args[i], pt);
    }

    bool saved_returned = c.returned;
    c.returned = false;
    c.return_value = make_default(type_from_name(fn.ret_type));
    bool ok = exec_stmt(fn.body, c);
    Value result = c.return_value;
    c.returned = saved_returned;
    --c.call_depth;

    if(!ok || c.failed) return make_default(type_from_name(fn.ret_type));
    if(fn.ret_type == "void") return make_default(VType::Float);
    return coerce(result, type_from_name(fn.ret_type));
}

static Value eval_call(const ExprPtr &e, RunCtx &c)
{
    int bid = e->builtin;
    if(e->fn) return call_user_function(*(const FunctionDef *) e->fn, e, c);
    // Builtins are already resolved to an id at link time; only unresolved call
    // names need the per-call string lookup.
    // 已解决连接时间的 builtins 到 id; 只有未解决的呼叫
    // 姓名需要每个调用字符串查询。
    if(bid < 0 && c.functions)
    {
        auto fit = c.functions->find(e->text);
        if(fit != c.functions->end()) return call_user_function(fit->second, e, c);
    }
    if(bid == GLB_vec2 || bid == GLB_vec3 || bid == GLB_vec4 ||
       bid == GLB_mat2 || bid == GLB_mat3 || bid == GLB_mat4 ||
       bid == GLB_float || bid == GLB_int || bid == GLB_bool)
    {
        ArgPop ap(c);
        ArgView args = collect_args(e, c);
        return eval_construct(e->text, args, c, e->line);
    }

    if(bid == GLB_texture2D)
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

    if(bid == GLB_textureCube || bid == GLB_texture)
    {
        if(e->args.size() < 2)
        {
            fail(c, "textureCube 需要 sampler 和 vec3 参数", e->line);
            return make_vec(4);
        }
        Value samp = eval_expr(e->args[0], c);
        Value dir = eval_expr(e->args[1], c);
        Value out = make_vec(4);
        float rgba[4] = {1, 1, 1, 1};
        if(c.sample_cube && type_is_vector(dir.type))
        {
            float d[3] = {0, 0, 0};
            for(int i = 0; i < 3; ++i) d[i] = dir.f[i];
            c.sample_cube(c.sample_cube_user, (int) samp.f[0], d, rgba);
        }
        else if(c.sample && type_is_vector(dir.type))
        {
            c.sample(c.sample_user, (int) samp.f[0], dir.f[0], dir.f[1], rgba);
        }
        for(int i = 0; i < 4; ++i) out.f[i] = rgba[i];
        return out;
    }

    ArgPop ap(c);
    ArgView args = collect_args(e, c);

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

    if(bid == GLB_abs) return unary_any([](float x) { return std::fabs(x); });
    if(bid == GLB_sign) return unary_any([](float x) { return (x > 0.0f) ? 1.0f : ((x < 0.0f) ? -1.0f : 0.0f); });
    if(bid == GLB_floor) return unary_any([](float x) { return std::floor(x); });
    if(bid == GLB_ceil) return unary_any([](float x) { return std::ceil(x); });
    if(bid == GLB_trunc) return unary_any([](float x) { return std::trunc(x); });
    if(bid == GLB_round) return unary_any([](float x) { return std::round(x); });
    if(bid == GLB_fract) return unary_any([](float x) { return x - std::floor(x); });
    if(bid == GLB_sin) return unary_any([](float x) { return fm::on() ? fm::sin_t(x) : std::sin(x); });
    if(bid == GLB_cos) return unary_any([](float x) { return fm::on() ? fm::cos_t(x) : std::cos(x); });
    if(bid == GLB_tan) return unary_any([](float x) { return fm::on() ? fm::tan_t(x) : std::tan(x); });
    if(bid == GLB_asin) return unary_any([](float x) { return fm::on() ? fm::asin_t(x) : std::asin(x); });
    if(bid == GLB_acos) return unary_any([](float x) { return fm::on() ? fm::acos_t(x) : std::acos(x); });
    if(bid == GLB_atan)
    {
        if(args.size() >= 2)
            return binary_any([](float y, float x) { return fm::on() ? fm::atan2_t(y, x) : std::atan2(y, x); });
        return unary_any([](float x) { return fm::on() ? fm::atan_t(x) : std::atan(x); });
    }
    if(bid == GLB_sqrt) return unary_any([](float x) { return std::sqrt(x); });
    if(bid == GLB_inversesqrt) return unary_any([](float x) {
        return fm::on() ? fm::rsqrt_t(x) : 1.0f / std::sqrt(x);
    });
    if(bid == GLB_exp) return unary_any([](float x) { return fm::on() ? fm::exp_t(x) : std::exp(x); });
    if(bid == GLB_exp2) return unary_any([](float x) { return fm::on() ? fm::exp2_t(x) : std::exp2(x); });
    if(bid == GLB_log) return unary_any([](float x) { return fm::on() ? fm::log_t(x) : std::log(x); });
    if(bid == GLB_log2) return unary_any([](float x) { return fm::on() ? fm::log2_t(x) : std::log2(x); });
    if(bid == GLB_radians) return unary_any([](float x) { return x * 0.017453292519943295f; });
    if(bid == GLB_degrees) return unary_any([](float x) { return x * 57.29577951308232f; });

    if(bid == GLB_mod) return binary_any([](float x, float y) { return fm::on() ? fm::mod_t(x, y) : std::fmod(x, y); });
    if(bid == GLB_pow) return binary_any([](float x, float y) { return fm::on() ? fm::pow_t(x, y) : std::pow(x, y); });

    if(bid == GLB_min || bid == GLB_max)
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
                out.f[i] = bid == GLB_min ? std::min(x, y) : std::max(x, y);
            }
            return out;
        }
        return make_float(bid == GLB_min ? std::min(args[0].f[0], args[1].f[0])
                                          : std::max(args[0].f[0], args[1].f[0]));
    }

    if(bid == GLB_clamp)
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

    if(bid == GLB_mix)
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

    if(bid == GLB_step)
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

    if(bid == GLB_smoothstep)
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

    if(bid == GLB_dot)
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

    if(bid == GLB_length)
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

    if(bid == GLB_normalize)
    {
        if(args.empty() || !type_is_vector(args[0].type))
        {
            fail(c, "normalize 需要一个向量", e->line);
            return make_vec(4);
        }
        int n = type_components(args[0].type);
        float s = 0;
        for(int i = 0; i < n; ++i) s += args[0].f[i] * args[0].f[i];
        const float inv = fm::on() ? fm::rsqrt_t(s) : (s > 0.0f ? 1.0f / std::sqrt(s) : 0.0f);
        Value out = make_vec(n);
        if(inv != 0.0f) for(int i = 0; i < n; ++i) out.f[i] = args[0].f[i] * inv;
        return out;
    }

    if(bid == GLB_distance)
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

    if(bid == GLB_cross)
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

    if(bid == GLB_reflect)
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

    if(bid == GLB_refract)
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

    if(bid == GLB_faceforward)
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
        Value *slot = slot_at(c, lhs->slot);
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
        Value *slot = slot_at(c, lhs->args[0]->slot);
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
        Value *slot = slot_at(c, lhs->args[0]->slot);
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
    {
        Value irv;
        if(ir_eval_into(e, c, &irv)) return irv;
    }
    switch(e->kind)
    {
        case Expr::Number: return make_float((float) e->number);
        case Expr::Ident: return eval_ident(e, c);
        case Expr::Unary:
        {
            const int uo = e->un;
            if(uo == GBU_PREINC || uo == GBU_PREDEC || uo == GBU_POSTINC || uo == GBU_POSTDEC)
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
            if(uo == GBU_NOT) return make_bool(!truthy(a));
            if(uo == GBU_POS) return a;
            if(uo < 0 ? (e->text == "-") : (uo == GBU_NEG))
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
            const int bo = e->bin;
            Value a = eval_expr(e->args[0], c);
            if(bo == GB_AND && !truthy(a)) return make_bool(false);
            if(bo == GB_OR && truthy(a)) return make_bool(true);
            Value b = eval_expr(e->args[1], c);
            if(bo >= 0) return eval_binary_fast(bo, a, b, c, e->line, e->text);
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
            if(e->swz[0] >= 0 && type_is_vector(base.type))
            {
                if(e->swz[1] < 0) return make_float(base.f[e->swz[0]]);
                int n = 2;
                while(n < 4 && e->swz[n] >= 0) ++n;
                Value out = make_vec(n);
                for(int i = 0; i < n; ++i) out.f[i] = base.f[e->swz[i]];
                return out;
            }
            return eval_swizzle(base, e->text, c, e->line);
        }
        case Expr::Index:
        {
            if(e->args[0] && e->args[0]->kind == Expr::Ident)
            {
                int as = e->args[0]->array_slot;
                if (c.arrays && as >= 0 && as < (int) c.arrays->size())
                {
                    Value iv = eval_expr(e->args[1], c);
                    int ai_n = 0;
                    if(!to_int(iv, &ai_n))
                    {
                        fail(c, "uniform array subscript is not an int", e->line);
                        return make_float(0);
                    }
                    const int av_comps = (*c.arrays)[(size_t) as].comps;
                    const int av_count = (*c.arrays)[(size_t) as].count;
                    const float *av_data = (*c.arrays)[(size_t) as].data;
                    // GL Out-of-bounds subscripts result in undefined behavior; here, they are clamped to a valid range,
                    // Avoids the entire draw failing outright due to a dirty index.
                    // GL 对越界下标是未定义行为；这里夹紧到合法范围，
                    // 避免整条 draw 因为脏索引而直接失败。
                    if(ai_n < 0) ai_n = 0;
                    if(ai_n >= av_count) ai_n = av_count > 0 ? av_count - 1 : 0;
                    Value out = (av_comps == 1) ? make_float(0.0f) : make_vec(av_comps);
                    if(av_data)
                        for(int k = 0; k < av_comps; ++k)
                            out.f[k] = av_data[(size_t) ai_n * (size_t) av_comps + k];
                    return out;
                }
            }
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
            for(const StmtPtr &child : s->stmts)
            {
                if(!exec_stmt(child, c)) return false;
                if(c.discarded || c.returned) break;
            }
            return true;
        }
        case Stmt::Decl:
        {
            VType t = type_from_name(s->type);
            for(size_t i = 0; i < s->vars.size(); ++i)
            {
                Value val = s->vars[i].second ? coerce(eval_expr(s->vars[i].second, c), t)
                                              : make_default(t);
                int slot = i < s->var_slots.size() ? s->var_slots[i] : -1;
                Value *dst = slot_at(c, slot);
                if(!dst)
                {
                    fail(c, "missing slot for " + s->vars[i].first, s->line);
                    return false;
                }
                *dst = val;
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
            if(s->op_id != 0)
            {
                Value old = eval_expr(s->lhs, c);
                if(s->op_id > 0) rhs = eval_binary_fast(s->op_id - 1, old, rhs, c, s->line, s->op);
                else rhs = eval_binary(s->op.substr(0, 1), old, rhs, c, s->line);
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
        auto sit = p->vs_stage.slot_of.find(v.name);
        if(sit != p->vs_stage.slot_of.end())
        {
            Value *sv = slot_at(c, sit->second);
            if(sv) val = *sv;
        }
        int n = type_components(type_from_name(v.type));
        for(int i = 0; i < v.floats && i < n; ++i) out[v.offset + i] = val.f[i];
    }
}

#include "glsl_vm.inc"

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
    p->uses_fragdepth = stmt_assigns_name(fs.main_body, "gl_FragDepth");
    for(const auto &kv : fs.functions)
        if(stmt_assigns_name(kv.second.body, "gl_FragDepth")) p->uses_fragdepth = true;

    // Varying layout: Assign float slots in the order of vertex declarations.
    // varying 布局：按 vertex 声明顺序分配 float 槽位。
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

    assign_stage_slots(&p->vs_stage, p->vs_body, &p->vs_functions, true);
    assign_stage_slots(&p->fs_stage, p->fs_body, &p->fs_functions, false);
    cache_const_values(p->vs_stage);
    cache_const_values(p->fs_stage);
    p->vs_scratch.resize((size_t) p->vs_stage.slot_count);
    p->fs_scratch.resize((size_t) p->fs_stage.slot_count);
    p->vs_arrays.resize((size_t) (p->vs_stage.array_count > 0 ? p->vs_stage.array_count : 1));
    p->fs_arrays.resize((size_t) (p->fs_stage.array_count > 0 ? p->fs_stage.array_count : 1));
    if (p->vs_args.size() < 128) p->vs_args.resize(128);
    if (p->fs_args.size() < 128) p->fs_args.resize(128);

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

int glsl_uses_fragdepth(const GlslProgram *p)
{
    return p && p->uses_fragdepth ? 1 : 0;
}

void glsl_set_point_coord(GlslProgram *p, float u, float v)
{
    if (!p) return;
    p->point_coord[0] = u;
    p->point_coord[1] = v;
}

int glsl_last_frag_depth(const GlslProgram *p, float *out)
{
    if (!p || !out || p->fs_stage.slot_fragdepth < 0) return 0;
    if (p->fs_stage.slot_fragdepth >= (int) p->fs_scratch.size()) return 0;
    *out = p->fs_scratch[(size_t) p->fs_stage.slot_fragdepth].f[0];
    return 1;
}

int glsl_last_point_size(const GlslProgram *p, float *out)
{
    if (!p || !out || p->vs_stage.slot_pointsize < 0) return 0;
    if (p->vs_stage.slot_pointsize >= (int) p->vs_scratch.size()) return 0;
    *out = p->vs_scratch[(size_t) p->vs_stage.slot_pointsize].f[0];
    return 1;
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

    p->vs_scratch.resize((size_t) p->vs_stage.slot_count);
    RunCtx c;
    c.p = p;
    c.slots = &p->vs_scratch;
    c.arrays = &p->vs_arrays;
    c.argarena = &p->vs_args;
    c.attribs = attribs;
    c.uniform_data = uniform_data;
    c.functions = &p->vs_functions;
    if(!init_globals(c, p->vs_stage, true))
    {
        p->runtime_error = c.error;
        if(std::getenv("GLSL_DBG_RT"))
            std::fprintf(stderr, "[glsl-dbg] vs init fail '%s'\n", c.error.c_str());
        return 0;
    }
    if(!ir_run_body(p->vs_body, c) && !exec_stmt(p->vs_body, c))
    {
        p->runtime_error = c.error;
        if(std::getenv("GLSL_DBG_RT"))
            std::fprintf(stderr, "[glsl-dbg] vs exec fail failed=%d '%s'\n",
                         c.failed, c.error.c_str());
        return 0;
    }

    Value pos = make_vec(4);
    if(Value *pv = slot_at(c, p->vs_stage.slot_value_out)) pos = coerce(*pv, VType::Vec4);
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

// Can the per-fragment setup be reduced to the varying-fed slots?
// Everything init_globals fills from uniforms, attributes and constants is the
// same for every sample of a draw, so it is written once and left alone. That
// is only safe if the body provably never writes one of those slots, and the
// only way to know the body's write set is to have compiled it: the IR
// compiler resolves every store target to a slot index. So this runs on the
// first sample whose body is fully on the IR, and a body that fell back to
// the tree walks keeps the plain per-sample setup.
// 每层裂缝的设置能缩小到不同饲料的槽吗?
// * 《大会正式记录,第五十八届会议,补编第5号》(A/C.6/61/Rev.1)。
// * 由制服、属性和常数填充的任何东西
// * 画图的每个样本都是一样的,所以它被写过一次,留下一个人. 那个
// * 只有在身体证明 从未写过其中一个插槽时 才安全
// * 唯一能知道身体的写作是编译: IR
// * 编译器将每个存储目标解为槽索引. 所以,这个运行在
// 第一次样本 身体完全在IR上, 和一个尸体 倒回到
// *树步保持平原每样布置.
static bool glsl_pf_on()
{
    static const bool v = [](){
        const char *e = std::getenv("WEBGLANCE_GLSL_PF");
        return !(e && e[0] == '0');
    }();
    return v;
}

static bool glsl_pf_analyze(GlslProgram *p)
{
    StageInfo &st = p->fs_stage;
    if(!p->fs_body || p->fs_body->ir_state != 1 || !p->fs_body->ir) return false;
    if(!st.const_cache_ok && !st.const_slots.empty()) return false;

    std::vector<char> is_static((size_t) st.slot_count, 0);
    for(const InitOp &op : st.init_ops)
        if(op.kind != InitOp::Varying && op.slot >= 0 && op.slot < st.slot_count)
            is_static[(size_t) op.slot] = 1;
    for(size_t i = 0; i < st.const_slots.size(); ++i)
    {
        int s = st.const_slots[i];
        if(s >= 0 && s < st.slot_count) is_static[(size_t) s] = 1;
    }

    const IrProg *pr = (const IrProg *) p->fs_body->ir;
    for(size_t i = 0; i < pr->code.size(); ++i)
    {
        const IrInst &in = pr->code[i];
        if(in.op != IR_STST && in.op != IR_STSW && in.op != IR_STCLR) continue;
        int slot = (int) in.k[0];
        if(slot >= 0 && slot < st.slot_count && is_static[(size_t) slot]) return false;
    }

    st.pf_vary_ops.clear();
    for(const InitOp &op : st.init_ops)
        if(op.kind == InitOp::Varying) st.pf_vary_ops.push_back(op);
    if(std::getenv("WEBGLANCE_GLSL_PFDBG"))
        std::fprintf(stderr, "[glsl-pf] on: init=%zu vary=%zu slots=%d\n",
                     st.init_ops.size(), st.pf_vary_ops.size(), st.slot_count);
    return true;
}

void glsl_fs_begin_draw(GlslProgram *p)
{
    if(p) ++p->fs_draw_epoch;
}

int glsl_run_fragment(GlslProgram *p, const float *varyings_in, const float *uniform_data,
                      const float frag_coord[4], int front_facing,
                      GlslSampleFn sample, void *sample_user, int *out_discarded,
                      float out_color[4])
{
    return glsl_run_fragment_cube(p, varyings_in, uniform_data, frag_coord, front_facing,
                                  sample, sample_user, nullptr, nullptr, out_discarded, out_color);
}
int glsl_run_fragment_cube(GlslProgram *p, const float *varyings_in, const float *uniform_data,
                           const float frag_coord[4], int front_facing,
                           GlslSampleFn sample, void *sample_user,
                           GlslSampleCubeFn sample_cube, void *sample_cube_user,
                           int *out_discarded, float out_color[4])
{
    if(!p || !p->fs_body) return 0;
    p->runtime_error.clear();

    p->fs_scratch.resize((size_t) p->fs_stage.slot_count);
    RunCtx c;
    c.p = p;
    c.slots = &p->fs_scratch;
    c.arrays = &p->fs_arrays;
    c.argarena = &p->fs_args;
    c.varyings_in = varyings_in;
    c.uniform_data = uniform_data;
    c.frag_coord = frag_coord;
    c.front_facing = front_facing != 0;
    c.functions = &p->fs_functions;
    c.sample = sample;
    c.sample_user = sample_user;
    c.sample_cube = sample_cube;
    c.sample_cube_user = sample_cube_user;
    // One full setup per draw, the rest of the samples only refresh what the
    // varyings actually feed. Decided once per program; see glsl_pf_analyze.
    // 每个图案一个完整的布局 其余的样本只能刷新
    // 不同的食物实际上。 每个程序决定一次;见glsl pf 分析.
    if(p->fs_stage.pf_state == 0 && p->fs_body->ir_state == 1)
    {
        const bool pf_ok = glsl_pf_on() && glsl_pf_analyze(p);
        p->fs_stage.pf_state = pf_ok ? 1 : -1;
        if(!pf_ok && std::getenv("WEBGLANCE_GLSL_PFDBG"))
            std::fprintf(stderr, "[glsl-pf] off: body_ir=%d const_ok=%d consts=%zu\n",
                         p->fs_body->ir_state, p->fs_stage.const_cache_ok ? 1 : 0,
                         p->fs_stage.const_slots.size());
    }
    const bool lite = p->fs_stage.pf_state == 1 && p->fs_draw_epoch >= 0 &&
                      p->fs_init_epoch == p->fs_draw_epoch;
    if(!lite)
    {
        if(!init_globals(c, p->fs_stage, false))
        {
            p->runtime_error = c.error;
            if(std::getenv("GLSL_DBG_RT"))
                std::fprintf(stderr, "[glsl-dbg] fs init fail '%s'\n", c.error.c_str());
            return 0;
        }
        p->fs_init_epoch = p->fs_draw_epoch;
    }
    else if(!init_globals(c, p->fs_stage, false, true))
    {
        p->runtime_error = c.error;
        return 0;
    }
    if(!ir_run_body(p->fs_body, c) && !exec_stmt(p->fs_body, c))
    {
        p->runtime_error = c.error;
        if(std::getenv("GLSL_DBG_RT"))
            std::fprintf(stderr, "[glsl-dbg] fs exec fail failed=%d '%s'\n",
                         c.failed, c.error.c_str());
        return 0;
    }

    Value col = make_vec(4);
    if(Value *cv = slot_at(c, p->fs_stage.slot_value_out)) col = coerce(*cv, VType::Vec4);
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

/* ==================================================== ES 3.x 源码规范化 */

static bool word_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static void replace_word(std::string &s, const std::string &from, const std::string &to)
{
    if(from.empty()) return;
    size_t p = 0;
    while((p = s.find(from, p)) != std::string::npos)
    {
        bool lb = (p == 0) || !word_char(s[p - 1]);
        size_t e = p + from.size();
        bool rb = (e >= s.size()) || !word_char(s[e]);
        if(lb && rb)
        {
            s.replace(p, from.size(), to);
            p += to.size();
        }
        else
        {
            p = e;
        }
    }
}

// Compress the ES 3.20 source code back into the ES 1.00 format recognized by the interpreter:
// Remove #version/#extension/#pragma/#define and precision lines, layout(...) prefixes
// In/out -> attribute/varying; fragment out variable -> gl_FragColor
// Texture()/textureLod()-> texture2D()(cube uses textureCube)
// Uint -> int, ivecN -> vecN (by floating-point approximation, sufficient precision)
// Note: Without a preprocessor, user-defined macros will be discarded, and the call site will fail to parse and report an error.
// 把 ES 3.20 源码压回解释器认识的 ES 1.00 形状：
// 去掉 #version/#extension/#pragma/#define 与 precision 行、layout(...) 前缀
// in/out -> attribute/varying；片元 out 变量 -> gl_FragColor
// texture()/textureLod() -> texture2D()（cube 走 textureCube）
// uint -> int，ivecN -> vecN（按浮点近似，精度够用）
// 注意：没有预处理器，用户自定义宏会被丢掉，调用处会解析失败并报错。
// ---------------- minimal GLSL preprocessor ----------------
// The interpreter used to drop every '#' line, so #ifdef blocks were parsed as
// live code. Library shaders (tdl / three.js era) wrap whole blocks in
// #ifdef FEATURE, which is exactly what broke electroShock: inactive branches
// still contained `uniform vec4 arr[SIZE];` declarations and the parser
// tripped over them. This handles object-like #define, #undef,
// #ifdef/#ifndef/#if/#elif/#else/#endif and drops
// #version/#extension/#pragma/#line. Function-like macros are only recorded as
// defined, never expanded: the call site then fails loudly instead of silently
// producing wrong code.
// --------- 最小 GLSL 预处理器 - - - - - - - - - - - - - - - - - ----
// * 译者曾将每行“ #” 都删除, 因此# ifdef 块被解析为
// * 直播代码。 图书馆遮蔽器( tdl / three.js 时代) 将整块包裹在
// *#ifdef FEATURE, 这正是断电的断层:不活动分支
// * 仍载有`单一的vec4 rr[SIZE]; ' 声明和解释
// *被他们绊倒。 这个处理对象类似#define,#undef,
// *#ifdef/#ifndef/#if/lif/#else/#endif和滴滴.
// *#版本/#扩展/#pragma/#行. 函数类宏仅记录为
// * 定义, 从未扩展: 呼叫网站随后响亮的失败, 而不是沉默的失败
// * 产生错误的代码。
struct PpCond
{
    bool parent = true;
    bool active = true;
    bool taken  = true;
};

struct PpFunc
{
    std::vector<std::string> params;
    std::string              body;
};

struct PpTable
{
    // Name maps to replacement text
    // 名称映射到替换文本
    std::unordered_map<std::string, std::string> object;
    // name -> function-like macro
    // 名称 - > 类似函数的宏
    std::unordered_map<std::string, PpFunc>      func;
    // name -> declared by any #define
    // 名称 - > 由任何 # define 声明
    std::unordered_map<std::string, bool>        defined;
};

static std::string pp_trim(const std::string &s)
{
    size_t b = s.find_first_not_of(" \t");
    if(b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

static std::string pp_expand_funcs(const std::string &s, const PpTable &pp, int depth);

static void pp_expand_objects(std::string &line, const PpTable &pp)
{
    for(int pass = 0; pass < 2; ++pass)
    {
        for(const auto &kv : pp.object)
        {
            if(kv.first.empty() || kv.second.empty()) continue;
            // platform constant, leave verbatim
            // 平台常数,逐字记录
            if(kv.first == "GL_ES") continue;
            replace_word(line, kv.first, kv.second);
        }
    }
}

// Expand object-style and function-style macros; function macros replace formal parameters with actual parameter literals, with a maximum nesting depth of 8.
// 展开对象式与函数式宏；函数宏按实参文本替换形参，嵌套深度上限 8。
static std::string pp_expand_funcs(const std::string &s, const PpTable &pp, int depth)
{
    if(depth > 8) return s;
    std::string out;
    size_t i = 0;
    while(i < s.size())
    {
        char ch = s[i];
        if(!(std::isalpha((unsigned char) ch) || ch == '_'))
        {
            out += ch;
            ++i;
            continue;
        }
        size_t st = i;
        while(i < s.size() && word_char(s[i])) ++i;
        std::string name = s.substr(st, i - st);
        auto fi = pp.func.find(name);
        size_t j = i;
        while(j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
        if(fi == pp.func.end() || j >= s.size() || s[j] != '(')
        {
            out += name;
            continue;
        }
        // Collect actual parameters: Split commas by parenthesis level
        // 收集实参：按括号层级切逗号
        std::vector<std::string> args;
        std::string cur;
        int d = 1;
        size_t k = j + 1;
        bool closed = false;
        for(; k < s.size(); ++k)
        {
            char c2 = s[k];
            if(c2 == '(') { ++d; cur += c2; }
            else if(c2 == ')')
            {
                --d;
                if(d == 0) { closed = true; break; }
                cur += c2;
            }
            else if(c2 == ',' && d == 1) { args.push_back(pp_trim(cur)); cur.clear(); }
            else cur += c2;
        }
        if(!closed)
        {
            // The parentheses are not closed. Keep them as they are and pass them on for subsequent parsing and error reporting.
            // 括号不闭合，原样保留，交给后续解析报错
            out += name;
            continue;
        }
        args.push_back(pp_trim(cur));
        if(args.size() == 1 && args[0].empty() && fi->second.params.empty()) args.clear();
        std::string body = fi->second.body;
        for(size_t a = 0; a < fi->second.params.size(); ++a)
        {
            std::string av = a < args.size() ? pp_expand_funcs(args[a], pp, depth + 1) : std::string();
            replace_word(body, fi->second.params[a], av);
        }
        out += pp_expand_funcs(body, pp, depth + 1);
        i = k + 1;
    }
    return out;
}

static void pp_expand_line(std::string &line, const PpTable &pp)
{
    pp_expand_objects(line, pp);
    line = pp_expand_funcs(line, pp, 0);
    // The function macro body may contain object macros
    // 函数宏体内可能再含对象宏
    pp_expand_objects(line, pp);
    line = pp_expand_funcs(line, pp, 0);
}

static bool pp_eval_if(const std::string &expr, const PpTable &pp);

static void pp_process(const std::string &src, std::string &out)
{
    PpTable pp;
    pp.defined["GL_ES"] = true;
    pp.defined["GL_FRAGMENT_PRECISION_HIGH"] = true;
    std::vector<PpCond> cond;
    std::istringstream in(src);
    std::string line;
    while(std::getline(in, line))
    {
        if(!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        size_t b = line.find_first_not_of(" \t");
        if(b == std::string::npos)
        {
            if(cond.empty() || cond.back().active) out += line + "\n";
            continue;
        }
        const bool active = cond.empty() || cond.back().active;
        if(line[b] != '#')
        {
            if(active) { std::string l = line; pp_expand_line(l, pp); out += l + "\n"; }
            // keep line numbering stable for error messages
            // 为错误消息保持行号稳定
            else out += "\n";
            continue;
        }
        std::string d = pp_trim(line.substr(b + 1));
        std::string word;
        size_t w = 0;
        while(w < d.size() && word_char(d[w])) { word += d[w]; ++w; }
        std::string rest = pp_trim(d.substr(w));
        if(word == "ifdef" || word == "ifndef")
        {
            std::string name;
            for(char c : rest) { if(word_char(c)) name += c; else break; }
            PpCond nc;
            nc.parent = active;
            bool has = pp.defined.count(name) != 0;
            nc.active = nc.parent && (word == "ifdef" ? has : !has);
            nc.taken = nc.active;
            cond.push_back(nc);
            out += "\n";
            continue;
        }
        if(word == "if")
        {
            PpCond nc;
            nc.parent = active;
            nc.active = nc.parent && pp_eval_if(rest, pp);
            nc.taken = nc.active;
            cond.push_back(nc);
            out += "\n";
            continue;
        }
        if(word == "elif")
        {
            if(!cond.empty())
            {
                PpCond &c = cond.back();
                if(c.taken) c.active = false;
                else
                {
                    c.active = c.parent && pp_eval_if(rest, pp);
                    c.taken = c.active;
                }
            }
            out += "\n";
            continue;
        }
        if(word == "else")
        {
            if(!cond.empty())
            {
                PpCond &c = cond.back();
                c.active = c.parent && !c.taken;
                c.taken = true;
            }
            out += "\n";
            continue;
        }
        if(word == "endif")
        {
            if(!cond.empty()) cond.pop_back();
            out += "\n";
            continue;
        }
        if(!active) { out += "\n"; continue; }
        if(word == "define")
        {
            std::string name;
            size_t k = 0;
            while(k < rest.size() && word_char(rest[k])) { name += rest[k]; ++k; }
            bool function_like = (k < rest.size() && rest[k] == '(');
            pp.defined[name] = true;
            if(!function_like)
            {
                std::string val = pp_trim(rest.substr(k));
                // Drop the trailing comment text
                // 去掉尾部注释
                size_t sl = val.find("//");
                if(sl != std::string::npos) val = pp_trim(val.substr(0, sl));
                size_t bl = val.find("/*");
                if(bl != std::string::npos) val = pp_trim(val.substr(0, bl));
                pp.object[name] = val;
            }
            else
            {
                size_t close = rest.find(')', k);
                PpFunc f;
                if(close != std::string::npos)
                {
                    std::string plist = rest.substr(k + 1, close - k - 1);
                    std::string pcur;
                    for(char c : plist)
                    {
                        if(c == ',') { f.params.push_back(pp_trim(pcur)); pcur.clear(); }
                        else pcur += c;
                    }
                    std::string plast = pp_trim(pcur);
                    if(!plast.empty() || !f.params.empty()) f.params.push_back(plast);
                    std::string val = pp_trim(rest.substr(close + 1));
                    size_t sl = val.find("//");
                    if(sl != std::string::npos) val = pp_trim(val.substr(0, sl));
                    size_t bl = val.find("/*");
                    if(bl != std::string::npos) val = pp_trim(val.substr(0, bl));
                    f.body = val;
                    pp.func[name] = f;
                }
            }
            out += "\n";
            continue;
        }
        if(word == "undef")
        {
            std::string name;
            for(char c : rest) { if(word_char(c)) name += c; else break; }
            pp.defined.erase(name);
            pp.object.erase(name);
            pp.func.erase(name);
            out += "\n";
            continue;
        }
        // #version / #extension / #pragma / #line / #error: drop
        // #版本 / #扩展 / #pragma / #行 / #错误 : 放下
        out += "\n";
    }
}

static bool pp_eval_if(const std::string &expr, const PpTable &pp)
{
    std::string s = expr;
    size_t p = 0;
    while((p = s.find("defined", p)) != std::string::npos)
    {
        bool lb = (p == 0) || !word_char(s[p - 1]);
        size_t e = p + 7;
        bool rb = (e >= s.size()) || !word_char(s[e]);
        if(!lb || !rb) { p = e; continue; }
        size_t q = e;
        while(q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
        std::string name;
        if(q < s.size() && s[q] == '(')
        {
            ++q;
            while(q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
            size_t st = q;
            while(q < s.size() && word_char(s[q])) ++q;
            name = s.substr(st, q - st);
            while(q < s.size() && s[q] != ')') ++q;
            if(q < s.size()) ++q;
        }
        else
        {
            size_t st = q;
            while(q < s.size() && word_char(s[q])) ++q;
            name = s.substr(st, q - st);
        }
        bool has = pp.defined.count(name) != 0;
        s.replace(p, q - p, has ? " 1 " : " 0 ");
        p += 3;
    }
    for(const auto &kv : pp.object)
    {
        if(kv.first.empty() || kv.second.empty()) continue;
        bool numeric = true;
        for(char c : kv.second)
            if(!(c == ' ' || c == '?' || (c >= '0' && c <= '9') || c == '-' || c == '+')) numeric = false;
        if(numeric) replace_word(s, kv.first, kv.second);
    }
    {
        std::string out2;
        for(size_t i = 0; i < s.size(); ++i)
        {
            if(word_char(s[i]))
            {
                size_t j = i;
                while(j < s.size() && word_char(s[j])) ++j;
                out2 += "0";
                i = j - 1;
            }
            else out2 += s[i];
        }
        s = out2;
    }
    struct Ev
    {
        const std::string &s;
        size_t i;
        explicit Ev(const std::string &str) : s(str), i(0) {}
        void skip() { while(i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i; }
        long long parse_or()
        {
            long long v = parse_and();
            for(;;)
            {
                skip();
                if(i + 1 < s.size() && s[i] == '|' && s[i + 1] == '|')
                {
                    i += 2;
                    long long r = parse_and();
                    v = (v || r) ? 1 : 0;
                }
                else return v;
            }
        }
        long long parse_and()
        {
            long long v = parse_unary();
            for(;;)
            {
                skip();
                if(i + 1 < s.size() && s[i] == '&' && s[i + 1] == '&')
                {
                    i += 2;
                    long long r = parse_unary();
                    v = (v && r) ? 1 : 0;
                }
                else return v;
            }
        }
        long long parse_unary()
        {
            skip();
            if(i < s.size() && s[i] == '!') { ++i; return parse_unary() ? 0 : 1; }
            if(i < s.size() && s[i] == '(')
            {
                ++i;
                long long v = parse_or();
                skip();
                if(i < s.size() && s[i] == ')') ++i;
                return v;
            }
            long long v = 0;
            bool neg = false;
            skip();
            if(i < s.size() && (s[i] == '-' || s[i] == '+')) { neg = (s[i] == '-'); ++i; skip(); }
            while(i < s.size() && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); ++i; }
            return neg ? -v : v;
        }
    } ev(s);
    return ev.parse_or() != 0;
}

std::string glsl_es3_normalize(const std::string &src, bool is_vertex)
{
    std::string pre;
    pp_process(src, pre);
    std::ostringstream body;
    std::istringstream in(pre);
    std::string line;
    std::string frag_name;
    while(std::getline(in, line))
    {
        if(!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        size_t b = line.find_first_not_of(" \t");
        if(b == std::string::npos)
        {
            body << line << "\n";
            continue;
        }
        if(line[b] == '#') continue;
        if(line.compare(b, 9, "precision") == 0)
        {
            // strip just the statement: minified shaders put everything on one line
            // 将语句脱落: 精密的遮阳器将所有东西放在一条线上
            size_t semi = line.find(';', b);
            if(semi == std::string::npos) continue;
            line.erase(b, semi - b + 1);
            size_t nb = line.find_first_not_of(" \t");
            if(nb == std::string::npos) continue;
            b = nb;
        }
        while(true)
        {
            size_t L = line.find("layout");
            if(L == std::string::npos) break;
            size_t R = line.find(')', L);
            if(R == std::string::npos) break;
            line.erase(L, R - L + 1);
        }
        if(!is_vertex && line.compare(b, 3, "out") == 0 &&
           (line.size() <= b + 3 || !word_char(line[b + 3])))
        {
            std::istringstream ls(line);
            std::string q, ty, nm;
            ls >> q >> ty >> nm;
            if(!nm.empty() && nm[0] != ';')
            {
                size_t semi = nm.find(';');
                if(semi != std::string::npos) nm = nm.substr(0, semi);
                frag_name = nm;
                continue;
            }
        }
        body << line << "\n";
    }
    std::string s = body.str();
    replace_word(s, "uint", "int");
    replace_word(s, "ivec2", "vec2");
    replace_word(s, "ivec3", "vec3");
    replace_word(s, "ivec4", "vec4");
    replace_word(s, "textureLod", "texture2D");
    if(is_vertex)
    {
        replace_word(s, "in", "attribute");
        replace_word(s, "out", "varying");
    }
    else
    {
        replace_word(s, "in", "varying");
        if(!frag_name.empty()) replace_word(s, frag_name, "gl_FragColor");
    }
    return s;
}

} /* namespace mini_ele */
