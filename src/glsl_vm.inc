/* ============================================================================
 * Flat IR for GLSL expression evaluation (zcat interpreter fast path)
 *
 * The tree walker costs ~20ns per AST node: recursion, a shared_ptr dereference
 * per child, and a 64-byte Value returned for every node.  This compiles one
 * expression into a straight line instruction list over 4-float registers and
 * runs it with a tight switch, with lane counts resolved at compile time.
 *
 * Coverage is deliberately conservative.  Anything outside the whitelist
 * (matrices, structs, arrays, bool/int results, user functions, unknown
 * builtins) makes compilation fail for that whole expression, and the node
 * keeps running through eval_expr.  Execution is never speculative: an
 * instruction whose operand type does not match the compiled lane count aborts
 * the run and signals the caller to fall back, so a bad guess can cost time
 * but cannot change a result.
 *
 * ZCAT_GLSL_IR=0 disables it; ZCAT_GLSL_IR_STATS=1 prints hit/miss counters.
 * ========================================================================= */

struct IrProg;

struct IrInst
{
    int op;
    int dst;
    int a, b, c;
    int la, lb, lc;
    float k[4];
};

enum IrOp
{
    IR_CONST = 0, IR_LOAD, IR_MOV, IR_ADD, IR_SUB, IR_MUL, IR_DIV,
    IR_NEG, IR_SWZ, IR_CTOR, IR_DOT, IR_NORM, IR_LEN,
    IR_ABS, IR_MIN, IR_MAX, IR_CLAMP, IR_MIX, IR_SQRT, IR_RSQRT,
    IR_POW, IR_SIN, IR_COS, IR_EXP2, IR_LOG2, IR_FLOOR, IR_CEIL,
    IR_STEP, IR_SMOOTH, IR_TEX2D, IR_TEXCUBE
};

enum { IR_MAXREG = 128 };

struct IrProg
{
    std::vector<IrInst> code;
    int nreg = 0;
    int root = -1;
    int lanes = 1;
};

struct IrStat { long long ok = 0, miss = 0, run = 0, bail = 0; };
static IrStat g_ir_stat;

static bool ir_on()
{
    static const bool on = []() {
        const char *s = std::getenv("ZCAT_GLSL_IR");
        return !(s && s[0] == '0');
    }();
    return on;
}

static int ir_new_reg(IrProg &pr)
{
    if(pr.nreg >= IR_MAXREG) return -1;
    return pr.nreg++;
}

static void ir_push(IrProg &pr, int op, int dst, int a, int b, int cc,
                    int la, int lb, int lc)
{
    IrInst in;
    in.op = op; in.dst = dst; in.a = a; in.b = b; in.c = cc;
    in.la = la; in.lb = lb; in.lc = lc;
    in.k[0] = in.k[1] = in.k[2] = in.k[3] = 0.0f;
    pr.code.push_back(in);
}

static bool ir_compile(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_lanes);

static bool ir_arg(const ExprPtr &e, size_t i, RunCtx &c, IrProg &pr, int *reg, int *lanes)
{
    if(!e || i >= e->args.size()) return false;
    return ir_compile(e->args[i], c, pr, reg, lanes);
}

static bool ir_binary_lanes(int la, int lb, int *n)
{
    if(la == lb) { *n = la; return true; }
    if(la == 1) { *n = lb; return true; }
    if(lb == 1) { *n = la; return true; }
    return false;
}

/* One-argument element-wise math builtin. */
static bool ir_unary_builtin(const ExprPtr &e, RunCtx &c, IrProg &pr,
                             int *out_reg, int *out_lanes)
{
    static const int ids[] = { GLB_abs, GLB_sqrt, GLB_floor, GLB_ceil,
                               GLB_sin, GLB_cos, GLB_log2, GLB_exp2, GLB_inversesqrt };
    static const int ops[] = { IR_ABS, IR_SQRT, IR_FLOOR, IR_CEIL,
                               IR_SIN, IR_COS, IR_LOG2, IR_EXP2, IR_RSQRT };
    static const int n = (int) (sizeof(ids) / sizeof(ids[0]));
    for(int i = 0; i < n; ++i)
    {
        if(e->builtin != ids[i]) continue;
        int r = 0, l = 0;
        if(!ir_arg(e, 0, c, pr, &r, &l) || l > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, ops[i], dst, r, 0, 0, l, 0, 0);
        *out_reg = dst;
        *out_lanes = l;
        return true;
    }
    return false;
}

static bool ir_compile_call(const ExprPtr &e, RunCtx &c, IrProg &pr,
                            int *out_reg, int *out_lanes)
{
    const int bid = e->builtin;
    if(bid < 0) return false;

    if(ir_unary_builtin(e, c, pr, out_reg, out_lanes)) return true;

    /* vecN constructors: flattened scalars/vectors must fill exactly N lanes. */
    if(bid == GLB_vec2 || bid == GLB_vec3 || bid == GLB_vec4)
    {
        const int want = bid == GLB_vec2 ? 2 : (bid == GLB_vec3 ? 3 : 4);
        const int nargs = (int) e->args.size();
        if(nargs <= 0 || nargs > 4) return false;
        int r0 = 0, l0 = 0, r1 = -1, l1 = 0, r2 = -1, l2 = 0, r3 = -1, l3 = 0;
        if(!ir_arg(e, 0, c, pr, &r0, &l0)) return false;
        if(nargs > 1 && !ir_arg(e, 1, c, pr, &r1, &l1)) return false;
        if(nargs > 2 && !ir_arg(e, 2, c, pr, &r2, &l2)) return false;
        if(nargs > 3 && !ir_arg(e, 3, c, pr, &r3, &l3)) return false;
        if(l0 + l1 + l2 + l3 < want) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_CTOR, dst, r0, r1, r2, l0, l1, l2);
        pr.code.back().k[0] = (float) r3;
        pr.code.back().k[1] = (float) l3;
        pr.code.back().k[2] = (float) want;
        *out_reg = dst;
        *out_lanes = want;
        return true;
    }

    /* texture2D(sampler, uv) / textureCube(sampler, dir) */
    if(bid == GLB_texture2D || bid == GLB_texture || bid == GLB_textureCube)
    {
        if(e->args.size() < 2) return false;
        const ExprPtr &samp = e->args[0];
        if(!samp || samp->kind != Expr::Ident || samp->slot < 0) return false;
        int uvreg = 0, uvl = 0;
        if(!ir_arg(e, 1, c, pr, &uvreg, &uvl)) return false;
        const bool cube = (bid == GLB_textureCube);
        if(uvl != (cube ? 3 : 2)) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, cube ? IR_TEXCUBE : IR_TEX2D, dst, uvreg, -1, 0, uvl, 0, 0);
        pr.code.back().k[0] = (float) samp->slot;
        *out_reg = dst;
        *out_lanes = 4;
        return true;
    }

    if(bid == GLB_dot)
    {
        int ar = 0, al = 0, br = 0, bl = 0;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        if(al != bl || al > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_DOT, dst, ar, br, 0, al, bl, 0);
        *out_reg = dst;
        *out_lanes = 1;
        return true;
    }

    if(bid == GLB_length || bid == GLB_normalize)
    {
        int r = 0, l = 0;
        if(!ir_arg(e, 0, c, pr, &r, &l) || l < 1 || l > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        if(bid == GLB_length)
        {
            ir_push(pr, IR_LEN, dst, r, 0, 0, l, 0, 0);
            *out_lanes = 1;
        }
        else
        {
            ir_push(pr, IR_NORM, dst, r, 0, 0, l, 0, 0);
            *out_lanes = l;
        }
        *out_reg = dst;
        return true;
    }

    if(bid == GLB_min || bid == GLB_max || bid == GLB_pow)
    {
        int ar = 0, al = 0, br = 0, bl = 0;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        int n = 0;
        if(!ir_binary_lanes(al, bl, &n) || n > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, bid == GLB_min ? IR_MIN : bid == GLB_max ? IR_MAX : IR_POW,
                dst, ar, br, 0, al, bl, 0);
        *out_reg = dst;
        *out_lanes = n;
        return true;
    }

    if(bid == GLB_clamp)
    {
        int ar = 0, al = 0, br = 0, bl = 0, cr = 0, cl = 0;
        if(e->args.size() < 3) return false;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        if(!ir_arg(e, 2, c, pr, &cr, &cl)) return false;
        int n = 0;
        if(!ir_binary_lanes(al, bl, &n)) return false;
        if(cl != 1 && cl != n) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_CLAMP, dst, ar, br, cr, al, bl, cl);
        *out_reg = dst;
        *out_lanes = n;
        return true;
    }

    if(bid == GLB_mix)
    {
        int ar = 0, al = 0, br = 0, bl = 0, cr = 0, cl = 0;
        if(e->args.size() < 3) return false;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        if(!ir_arg(e, 2, c, pr, &cr, &cl)) return false;
        if(al != bl || al > 4) return false;
        if(cl != 1 && cl != al) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_MIX, dst, ar, br, cr, al, bl, cl);
        *out_reg = dst;
        *out_lanes = al;
        return true;
    }

    if(bid == GLB_step)
    {
        int er = 0, el = 0, xr = 0, xl = 0;
        if(e->args.size() < 2) return false;
        if(!ir_arg(e, 0, c, pr, &er, &el)) return false;
        if(!ir_arg(e, 1, c, pr, &xr, &xl)) return false;
        if(el != 1 || xl > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_STEP, dst, er, xr, 0, el, xl, 0);
        *out_reg = dst;
        *out_lanes = xl;
        return true;
    }

    if(bid == GLB_smoothstep)
    {
        int e0 = 0, l0 = 0, e1 = 0, l1 = 0, xr = 0, xl = 0;
        if(e->args.size() < 3) return false;
        if(!ir_arg(e, 0, c, pr, &e0, &l0)) return false;
        if(!ir_arg(e, 1, c, pr, &e1, &l1)) return false;
        if(!ir_arg(e, 2, c, pr, &xr, &xl)) return false;
        if(l0 != 1 || l1 != 1 || xl > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_SMOOTH, dst, e0, e1, xr, l0, l1, xl);
        *out_reg = dst;
        *out_lanes = xl;
        return true;
    }

    return false;
}

static bool ir_compile(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_lanes)
{
    if(!e) return false;
    switch(e->kind)
    {
        case Expr::Number:
        {
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, IR_CONST, dst, 0, 0, 0, 1, 0, 0);
            pr.code.back().k[0] = (float) e->number;
            *out_reg = dst;
            *out_lanes = 1;
            return true;
        }
        case Expr::Ident:
        {
            if(e->slot < 0 || !c.slots) return false;
            if(e->slot >= (int) c.slots->size()) return false;
            const VType t = (*c.slots)[(size_t) e->slot].type;
            if(t != VType::Float && !type_is_vector(t)) return false;
            const int n = type_components(t);
            if(n < 1 || n > 4) return false;
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, IR_LOAD, dst, 0, 0, 0, n, 0, 0);
            pr.code.back().k[0] = (float) e->slot;
            *out_reg = dst;
            *out_lanes = n;
            return true;
        }
        case Expr::Field:
        {
            if(e->args.empty() || !e->args[0]) return false;
            if(e->swz[0] < 0) return false;
            int n = 0;
            for(int i = 0; i < 4; ++i)
            {
                if(e->swz[i] < 0) break;
                ++n;
            }
            if(n < 1 || n > 4) return false;
            int sr = 0, sl = 0;
            if(!ir_compile(e->args[0], c, pr, &sr, &sl)) return false;
            if(sl > 4) return false;
            for(int i = 0; i < n; ++i)
                if(e->swz[i] >= sl) return false;
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, IR_SWZ, dst, sr, 0, 0, n, 0, 0);
            for(int i = 0; i < n; ++i) pr.code.back().k[i] = (float) e->swz[i];
            *out_reg = dst;
            *out_lanes = n;
            return true;
        }
        case Expr::Unary:
        {
            const int uo = e->un;
            if(uo != GBU_NEG && uo != GBU_POS) return false;
            int r = 0, l = 0;
            if(!ir_arg(e, 0, c, pr, &r, &l) || l < 1 || l > 4) return false;
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, uo == GBU_NEG ? IR_NEG : IR_MOV, dst, r, 0, 0, l, 0, 0);
            *out_reg = dst;
            *out_lanes = l;
            return true;
        }
        case Expr::Binary:
        {
            const int bop = e->bin;
            if(bop != GB_ADD && bop != GB_SUB && bop != GB_MUL && bop != GB_DIV) return false;
            int ar = 0, al = 0, br = 0, bl = 0;
            if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
            if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
            int n = 0;
            if(!ir_binary_lanes(al, bl, &n) || n > 4) return false;
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            const int op = bop == GB_ADD ? IR_ADD : bop == GB_SUB ? IR_SUB :
                           bop == GB_MUL ? IR_MUL : IR_DIV;
            ir_push(pr, op, dst, ar, br, 0, al, bl, 0);
            *out_reg = dst;
            *out_lanes = n;
            return true;
        }
        case Expr::Call:
            return ir_compile_call(e, c, pr, out_reg, out_lanes);
        default:
            return false;
    }
}

/* Runs a compiled expression into `regs`.  Returns false when an operand type
 * no longer matches the compiled lane count. */
static bool ir_exec(const IrProg &pr, RunCtx &c, float (*regs)[4])
{
    const IrInst *code = pr.code.data();
    const int n = (int) pr.code.size();
    for(int i = 0; i < n; ++i)
    {
        const IrInst &in = code[i];
        float *d = regs[in.dst];
        switch(in.op)
        {
            case IR_CONST:
                d[0] = in.k[0];
                break;
            case IR_MOV:
            {
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j) d[j] = a[j];
                break;
            }
            case IR_LOAD:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) return false;
                const Value &v = (*c.slots)[(size_t) slot];
                if(!type_is_vector(v.type) && v.type != VType::Float) return false;
                const int have = type_components(v.type);
                if(have != in.la || have > 4) return false;
                for(int j = 0; j < have; ++j) d[j] = v.f[j];
                break;
            }
            case IR_ADD: case IR_SUB: case IR_MUL: case IR_DIV:
            {
                const float *a = regs[in.a];
                const float *b = regs[in.b];
                const int na = in.la, nb = in.lb;
                const int nout = na > nb ? na : nb;
                for(int j = 0; j < nout; ++j)
                {
                    const float x = na == 1 ? a[0] : a[j];
                    const float y = nb == 1 ? b[0] : b[j];
                    d[j] = in.op == IR_ADD ? x + y :
                           in.op == IR_SUB ? x - y :
                           in.op == IR_MUL ? x * y : (y == 0.0f ? 0.0f : x / y);
                }
                break;
            }
            case IR_NEG:
            {
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j) d[j] = -a[j];
                break;
            }
            case IR_SWZ:
            {
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j) d[j] = a[(int) in.k[j]];
                break;
            }
            case IR_CTOR:
            {
                const int want = (int) in.k[2];
                const int r3 = (int) in.k[0], l3 = (int) in.k[1];
                int at = 0;
                const int src[4] = { in.a, in.b, in.c, r3 };
                const int lsrc[4] = { in.la, in.lb, in.lc, l3 };
                for(int s = 0; s < 4 && at < want; ++s)
                {
                    if(src[s] < 0 || lsrc[s] <= 0) continue;
                    const float *a = regs[src[s]];
                    for(int j = 0; j < lsrc[s] && at < want; ++j) d[at++] = a[j];
                }
                if(at < want) return false;
                break;
            }
            case IR_DOT:
            {
                const float *a = regs[in.a], *b = regs[in.b];
                float s = 0.0f;
                for(int j = 0; j < in.la; ++j) s += a[j] * b[j];
                d[0] = s;
                break;
            }
            case IR_LEN: case IR_NORM:
            {
                const float *a = regs[in.a];
                float s = 0.0f;
                for(int j = 0; j < in.la; ++j) s += a[j] * a[j];
                if(s <= 0.0f) { d[0] = 0.0f; if(in.op == IR_NORM) return false; break; }
                const float r = fm::rsqrt_t(s);
                if(in.op == IR_LEN) { d[0] = s * r; break; }
                for(int j = 0; j < in.la; ++j) d[j] = a[j] * r;
                break;
            }
            case IR_ABS:
            {
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j) d[j] = std::fabs(a[j]);
                break;
            }
            case IR_FLOOR: case IR_CEIL: case IR_SIN: case IR_COS:
            case IR_LOG2: case IR_EXP2: case IR_SQRT: case IR_RSQRT:
            {
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j)
                {
                    const float x = a[j];
                    d[j] = in.op == IR_FLOOR ? std::floor(x) :
                           in.op == IR_CEIL  ? std::ceil(x) :
                           in.op == IR_SIN   ? fm::sin_t(x) :
                           in.op == IR_COS   ? fm::cos_t(x) :
                           in.op == IR_LOG2  ? fm::log2_t(x) :
                           in.op == IR_EXP2  ? fm::exp2_t(x) :
                           in.op == IR_SQRT  ? (x > 0.0f ? x * fm::rsqrt_t(x) : 0.0f) :
                                               (x > 0.0f ? fm::rsqrt_t(x) : 0.0f);
                }
                break;
            }
            case IR_MIN: case IR_MAX: case IR_POW:
            {
                const float *a = regs[in.a], *b = regs[in.b];
                const int na = in.la, nb = in.lb;
                const int nout = na > nb ? na : nb;
                for(int j = 0; j < nout; ++j)
                {
                    const float x = na == 1 ? a[0] : a[j];
                    const float y = nb == 1 ? b[0] : b[j];
                    d[j] = in.op == IR_MIN ? (x < y ? x : y) :
                           in.op == IR_MAX ? (x > y ? x : y) : fm::pow_t(x, y);
                }
                break;
            }
            case IR_CLAMP:
            {
                const float *a = regs[in.a], *b = regs[in.b], *cc = regs[in.c];
                const int na = in.la, nb = in.lb, nc = in.lc;
                for(int j = 0; j < na; ++j)
                {
                    const float x = a[j];
                    const float lo = nb == 1 ? b[0] : b[j];
                    const float hi = nc == 1 ? cc[0] : cc[j];
                    d[j] = x < lo ? lo : (x > hi ? hi : x);
                }
                break;
            }
            case IR_MIX:
            {
                const float *a = regs[in.a], *b = regs[in.b], *cc = regs[in.c];
                const int nc = in.lc;
                for(int j = 0; j < in.la; ++j)
                {
                    const float t = nc == 1 ? cc[0] : cc[j];
                    d[j] = a[j] + (b[j] - a[j]) * t;
                }
                break;
            }
            case IR_STEP:
            {
                const float *e0 = regs[in.a], *x = regs[in.b];
                for(int j = 0; j < in.lb; ++j) d[j] = x[j] < e0[0] ? 0.0f : 1.0f;
                break;
            }
            case IR_SMOOTH:
            {
                const float *e0 = regs[in.a], *e1 = regs[in.b], *x = regs[in.c];
                const float lo = e0[0], hi = e1[0], span = hi - lo;
                if(span == 0.0f) return false;
                for(int j = 0; j < in.lc; ++j)
                {
                    float t = (x[j] - lo) / span;
                    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                    d[j] = t * t * (3.0f - 2.0f * t);
                }
                break;
            }
            case IR_TEX2D: case IR_TEXCUBE:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) return false;
                const int unit = (int) (*c.slots)[(size_t) slot].f[0];
                const float *uv = regs[in.a];
                float rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if(in.op == IR_TEX2D)
                {
                    if(!c.sample) return false;
                    c.sample(c.sample_user, unit, uv[0], uv[1], rgba);
                }
                else
                {
                    if(!c.sample_cube) return false;
                    float dir[3] = {uv[0], uv[1], uv[2]};
                    c.sample_cube(c.sample_cube_user, unit, dir, rgba);
                }
                for(int j = 0; j < 4; ++j) d[j] = rgba[j];
                break;
            }
            default:
                return false;
        }
    }
    return true;
}

/* Fast path hook, called at the top of eval_expr. */
static bool ir_eval_into(const ExprPtr &e, RunCtx &c, Value *out)
{
    if(!ir_on() || !e) return false;
    if(e->ir_state < 0) return false;
    if(e->ir_state == 0)
    {
        IrProg *pr = new IrProg();
        int r = 0, l = 0;
        if(ir_compile(e, c, *pr, &r, &l))
        {
            pr->root = r;
            pr->lanes = l;
            e->ir = (void *) pr;
            e->ir_state = 1;
            ++g_ir_stat.ok;
        }
        else
        {
            delete pr;
            e->ir = nullptr;
            e->ir_state = -1;
            ++g_ir_stat.miss;
            return false;
        }
    }
    IrProg *pr = (IrProg *) e->ir;
    if(!pr || pr->root < 0) return false;
    static float regs[IR_MAXREG][4];
    if(!ir_exec(*pr, c, regs))
    {
        ++g_ir_stat.bail;
        return false;
    }
    ++g_ir_stat.run;
    const int lanes = pr->lanes;
    Value v = (lanes == 1) ? make_float(regs[pr->root][0]) : make_vec(lanes);
    for(int j = 0; j < lanes && j < 4; ++j) v.f[j] = regs[pr->root][j];
    *out = v;
    return true;
}

static void ir_report_stats()
{
    if(!std::getenv("ZCAT_GLSL_IR_STATS")) return;
    std::fprintf(stderr, "[glsl-ir] compiled=%lld fastpath=%lld miss=%lld bail=%lld\n",
                 g_ir_stat.ok, g_ir_stat.run, g_ir_stat.miss, g_ir_stat.bail);
}
