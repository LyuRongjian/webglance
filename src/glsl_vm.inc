/* ============================================================================
 * Flat IR for GLSL expression evaluation (software raster interpreter fast path)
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
 * WEBGLANCE_GLSL_IR=0 disables it; WEBGLANCE_GLSL_IR_STATS=1 prints hit/miss counters.
 * ========================================================================= */

struct IrProg;

/* Subexpression cache row: an expression already compiled into a register, plus
 * the slots it read so a store can drop the reuse. */
struct IrCseEnt
{
    unsigned hash = 0;
    ExprPtr e;
    int reg = -1;
    int lanes = 1;
    int nslot = 0;
    int slots[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    bool dead = false;
};

struct IrInst
{
    int op;
    int dst;
    int a, b, c, d;
    int la, lb, lc, ld;
    float k[4];
};

enum IrOp
{
    IR_CONST = 0, IR_LOAD, IR_MOV, IR_ADD, IR_SUB, IR_MUL, IR_DIV,
    IR_NEG, IR_SWZ, IR_CTOR, IR_DOT, IR_NORM, IR_LEN,
    IR_ABS, IR_MIN, IR_MAX, IR_CLAMP, IR_MIX, IR_SQRT, IR_RSQRT,
    IR_POW, IR_SIN, IR_COS, IR_EXP2, IR_LOG2, IR_FLOOR, IR_CEIL,
    IR_STEP, IR_SMOOTH, IR_TEX2D, IR_TEXCUBE,
    IR_MULK, IR_TEXW, IR_TEXOFF2,
    /* matrix class: dst/a carry IR_MATBIT | matrix register index */
    IR_MATLOAD, IR_MATCTOR, IR_MATVEC, IR_VECMAT, IR_MATMAT, IR_MATCOL,
    IR_REFRACT, IR_REFLECT, IR_CROSS, IR_DIST, IR_MOD,
    /* statement-level: straight-line bodies */
    IR_STLD, IR_STST, IR_STSW, IR_STCLR
};

enum { IR_MAXREG = 128, IR_MAXMAT = 32 };
/* Matrix operands live in a separate 16-float register file and are tagged
 * with this bit so a vector instruction can never mistake one for a vec4. */
enum { IR_MATBIT = 0x100, IR_MATIDX = 0xff };

struct IrProg
{
    std::vector<IrInst> code;
    int nreg = 0;
    int nmat = 0;
    int root = -1;
    int lanes = 1;      /* >0 vector lane count, <0 matrix dimension (negated) */
    std::vector<IrCseEnt> cse;
};

static float g_ir_mregs[IR_MAXMAT][16];

struct IrStat { long long ok = 0, miss = 0, run = 0, bail = 0, body_run = 0, body_miss = 0; };
static IrStat g_ir_stat;
static void ir_report_stats();

static bool ir_on()
{
    static const bool on = []() {
        const char *s = std::getenv("WEBGLANCE_GLSL_IR");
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
    in.op = op; in.dst = dst; in.a = a; in.b = b; in.c = cc; in.d = -1;
    in.la = la; in.lb = lb; in.lc = lc; in.ld = 0;
    in.k[0] = in.k[1] = in.k[2] = in.k[3] = 0.0f;
    pr.code.push_back(in);
}

static int ir_new_mat(IrProg &pr)
{
    if(pr.nmat >= IR_MAXMAT) return -1;
    return pr.nmat++;
}

/* Local variable types known at compile time: runtime slot types are stale before the
   first store, so the statement compiler records declared lanes here. */
typedef std::vector<std::pair<int, int> > IrLocals;
static const IrLocals *g_ir_cur_locals = nullptr;

static bool ir_compile(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_lanes);
static bool ir_compile_mat(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_dim);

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

/* ---- per-draw texture coordinate offsets -------------------------------
 *
 * A blur tap reads `v_texCoord.x - 0.5 * blurSize.x`: one half changes with
 * every fragment, the other at most once per draw.  The second half is
 * compiled into a small instruction list of its own and re-run only when a
 * slot it reads has changed value - for a uniform that is once per draw, for a
 * varying it is every fragment and the split simply costs what it cost before.
 * Nothing is approximated here, only cached; if the guess about which half is
 * stable turns out wrong the check fails on every fragment and the arithmetic
 * is exactly the arithmetic of the unsplit form. */
struct IrOff
{
    IrProg *sub = nullptr;
    int root = 0;
    int nslots = 0;
    int slots[4] = {0, 0, 0, 0};
    bool valid = false;
    float last[4][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}};
    float val = 0.0f;
};

static std::vector<IrOff> g_ir_offs;
static float g_ir_offregs[16][4];
static bool g_ir_no_off = false;   /* set while compiling an offset list itself */
static bool ir_off_fetch(int idx, RunCtx &c, float *out);

/* Walks an expression for the two properties the split heuristic needs. */
static void ir_expr_scan(const ExprPtr &e, int depth, bool *has_id, bool *has_num)
{
    if(!e || depth > 6) return;
    if(e->kind == Expr::Ident) { *has_id = true; return; }
    if(e->kind == Expr::Number) { *has_num = true; return; }
    for(size_t i = 0; i < e->args.size(); ++i)
        ir_expr_scan(e->args[i], depth + 1, has_id, has_num);
}

/* The offset list runs on its own register file, so it must be small and must
 * not fetch textures. */
static bool ir_off_simple(const IrProg &sub)
{
    if(sub.nreg > 16 || sub.code.size() > 24) return false;
    for(size_t i = 0; i < sub.code.size(); ++i)
    {
        const int op = sub.code[i].op;
        if(op == IR_TEX2D || op == IR_TEXCUBE || op == IR_TEXW || op == IR_TEXOFF2) return false;
    }
    return true;
}

static int ir_add_off(const IrProg &sub, int root)
{
    if((int) g_ir_offs.size() >= 128) return -1;
    IrOff o;
    o.root = root;
    for(size_t i = 0; i < sub.code.size(); ++i)
    {
        if(sub.code[i].op != IR_LOAD) continue;
        const int sl = (int) sub.code[i].k[0];
        bool dup = false;
        for(int j = 0; j < o.nslots; ++j) if(o.slots[j] == sl) dup = true;
        if(!dup)
        {
            if(o.nslots >= 4) return -1;
            o.slots[o.nslots++] = sl;
        }
    }
    o.sub = new IrProg(sub);
    g_ir_offs.push_back(o);
    return (int) g_ir_offs.size() - 1;
}

/* Which half of one coordinate channel stays in the main instruction list: the
 * other half is the one that can be cached per draw. */
static const ExprPtr *ir_uv_base(const ExprPtr &ch, int *sign)
{
    *sign = 1;
    if(!ch || ch->kind != Expr::Binary || ch->args.size() != 2) return nullptr;
    if(ch->bin == GB_SUB) { *sign = -1; return &ch->args[0]; }
    if(ch->bin != GB_ADD) return nullptr;
    bool idA = false, numA = false, idB = false, numB = false;
    ir_expr_scan(ch->args[0], 0, &idA, &numA);
    ir_expr_scan(ch->args[1], 0, &idB, &numB);
    /* A constant-scaled term is the usual shape of a per-draw offset. */
    return (numA && !numB) ? &ch->args[1] : &ch->args[0];
}

/* Single-component swizzle of an identifier, e.g. v_texCoord.x. */
static bool ir_uv_field(const ExprPtr &e, int *slot, int *idx)
{
    *slot = -1;
    *idx = -1;
    if(!e || e->kind != Expr::Field || e->args.size() != 1 || !e->args[0]) return false;
    if(e->args[0]->kind != Expr::Ident) return false;
    if(e->swz[0] < 0 || e->swz[1] >= 0) return false;
    *slot = e->args[0]->slot;
    *idx = e->swz[0];
    return *slot >= 0;
}

/* Compiles the non-base half of a channel into an offset entry. */
static bool ir_uv_offidx(const ExprPtr &ch, const ExprPtr &base, int sign,
                         RunCtx &c, int *off_idx)
{
    *off_idx = -1;
    const ExprPtr &offs = (&ch->args[0] == &base) ? ch->args[1] : ch->args[0];
    IrProg sub;
    const bool saved = g_ir_no_off;
    g_ir_no_off = true;
    int orr = 0, ol = 0;
    const bool ok = ir_compile(offs, c, sub, &orr, &ol);
    g_ir_no_off = saved;
    if(!ok || ol != 1) return false;
    if(sign < 0)
    {
        const int nr = ir_new_reg(sub);
        if(nr < 0) return false;
        ir_push(sub, IR_NEG, nr, orr, 0, 0, 1, 0, 0);
        orr = nr;
    }
    if(!ir_off_simple(sub)) return false;
    *off_idx = ir_add_off(sub, orr);
    return *off_idx >= 0;
}

/* Base vec2 of a fetch whose coordinate is (base + per-draw offset). */
static bool ir_compile_uvoff(const ExprPtr &uv, RunCtx &c, IrProg &pr,
                             int *out_reg, int *off_x, int *off_y)
{
    if(!uv || uv->kind != Expr::Call || uv->builtin != GLB_vec2) return false;
    if(uv->args.size() != 2 || !uv->args[0] || !uv->args[1]) return false;
    int s0 = 1, s1 = 1, ox = -1, oy = -1;
    const ExprPtr *b0 = ir_uv_base(uv->args[0], &s0);
    const ExprPtr *b1 = ir_uv_base(uv->args[1], &s1);
    if(!b0 || !b1) return false;
    if(!ir_uv_offidx(uv->args[0], *b0, s0, c, &ox)) return false;
    if(!ir_uv_offidx(uv->args[1], *b1, s1, c, &oy)) return false;
    if(ox < 0 && oy < 0) return false;
    /* vec2(v.x + dx, v.y + dy) needs neither a swizzle nor a constructor per
     * fragment: the whole varying is already in a slot as a vec2. */
    int breg = -1;
    int fsx = -1, fsi = -1, fsy = -1, fji = -1;
    if(ir_uv_field(*b0, &fsx, &fsi) && ir_uv_field(*b1, &fsy, &fji) &&
       fsx >= 0 && fsx == fsy && fsi == 0 && fji == 1)
    {
        int r = 0, l = 0;
        if(ir_compile((*b0)->args[0], c, pr, &r, &l) && l == 2) breg = r;
    }
    if(breg < 0)
    {
        int r0 = 0, l0 = 0, r1 = 0, l1 = 0;
        if(!ir_compile(*b0, c, pr, &r0, &l0) || l0 != 1) return false;
        if(!ir_compile(*b1, c, pr, &r1, &l1) || l1 != 1) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_CTOR, dst, r0, r1, -1, 1, 1, 0);
        IrInst &ci = pr.code.back();
        ci.k[0] = -1.0f;
        ci.k[1] = -1.0f;
        ci.k[2] = 2.0f;
        ci.k[3] = 0.0f;
        breg = dst;
    }
    *out_reg = breg;
    *off_x = ox;
    *off_y = oy;
    return true;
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
        if(nargs == 1 && l0 == 1)
        {
            /* vecN(scalar) splats in eval_construct. */
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, IR_CTOR, dst, r0, -1, -1, 1, 0, 0);
            pr.code.back().k[2] = (float) want;
            pr.code.back().k[3] = 1.0f;
            *out_reg = dst;
            *out_lanes = want;
            return true;
        }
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
        const bool cube = (bid == GLB_textureCube);
        /* A 2D fetch whose coordinate splits into a per-fragment part plus a
         * per-draw offset needs no per-fragment arithmetic for the offset at
         * all: base stays in one register, the offset is recomputed once. */
        if(!cube && !g_ir_no_off)
        {
            int br = 0, ox = -1, oy = -1;
            if(ir_compile_uvoff(e->args[1], c, pr, &br, &ox, &oy))
            {
                const int dst = ir_new_reg(pr);
                if(dst < 0) return false;
                ir_push(pr, IR_TEXOFF2, dst, br, -1, 0, 2, 0, 0);
                IrInst &ti = pr.code.back();
                ti.k[0] = (float) ox;
                ti.k[1] = 0.0f;
                ti.k[2] = (float) samp->slot;
                ti.k[3] = (float) oy;
                *out_reg = dst;
                *out_lanes = 4;
                return true;
            }
        }
        int uvreg = 0, uvl = 0;
        if(!ir_arg(e, 1, c, pr, &uvreg, &uvl)) return false;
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

    if(bid == GLB_min || bid == GLB_max || bid == GLB_pow || bid == GLB_mod)
    {
        int ar = 0, al = 0, br = 0, bl = 0;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        int n = 0;
        if(!ir_binary_lanes(al, bl, &n) || n > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, bid == GLB_min ? IR_MIN : bid == GLB_max ? IR_MAX :
                bid == GLB_pow ? IR_POW : IR_MOD,
                dst, ar, br, 0, al, bl, 0);
        *out_reg = dst;
        *out_lanes = n;
        return true;
    }

    if(bid == GLB_reflect || bid == GLB_refract || bid == GLB_cross)
    {
        const int want = bid == GLB_refract ? 3 : 2;
        if((int) e->args.size() < want) return false;
        int ar = 0, al = 0, br = 0, bl = 0, cr = 0, cl = 0;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        if(al != bl || al < 1 || al > 4) return false;
        if(bid == GLB_cross && al != 3) return false;
        if(bid == GLB_refract)
        {
            if(!ir_arg(e, 2, c, pr, &cr, &cl)) return false;
            if(cl != 1) return false;
        }
        if(bid == GLB_cross)
        {
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, IR_CROSS, dst, ar, br, 0, al, bl, 0);
            *out_reg = dst;
            *out_lanes = 3;
            return true;
        }
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, bid == GLB_reflect ? IR_REFLECT : IR_REFRACT, dst, ar, br, cr, al, bl, cl);
        *out_reg = dst;
        *out_lanes = al;
        return true;
    }

    if(bid == GLB_distance)
    {
        int ar = 0, al = 0, br = 0, bl = 0;
        if(!ir_arg(e, 0, c, pr, &ar, &al)) return false;
        if(!ir_arg(e, 1, c, pr, &br, &bl)) return false;
        int n = 0;
        if(!ir_binary_lanes(al, bl, &n) || n > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_DIST, dst, ar, br, 0, al, bl, 0);
        *out_reg = dst;
        *out_lanes = 1;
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

/* Matrix-class compiler.  Matrix values never enter the 4-float register file;
 * they live in g_ir_mregs and every reference is tagged with IR_MATBIT so a
 * vector instruction can never mistake a 4x4 for a vec4. */
static bool ir_compile_mat(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_dim)
{
    if(!e) return false;
    if(e->kind == Expr::Ident)
    {
        if(e->slot < 0 || !c.slots) return false;
        if(e->slot >= (int) c.slots->size()) return false;
        const VType t = (*c.slots)[(size_t) e->slot].type;
        if(!type_is_matrix(t)) return false;
        const int dim = t == VType::Mat2 ? 2 : t == VType::Mat3 ? 3 : 4;
        const int midx = ir_new_mat(pr);
        if(midx < 0) return false;
        ir_push(pr, IR_MATLOAD, IR_MATBIT | midx, 0, 0, 0, dim, 0, 0);
        pr.code.back().k[0] = (float) e->slot;
        *out_reg = IR_MATBIT | midx;
        *out_dim = dim;
        return true;
    }
    if(e->kind != Expr::Call) return false;
    const int bid = e->builtin;
    if(bid != GLB_mat2 && bid != GLB_mat3 && bid != GLB_mat4) return false;
    const int dim = bid == GLB_mat2 ? 2 : bid == GLB_mat3 ? 3 : 4;
    const int nargs = (int) e->args.size();
    if(nargs <= 0 || nargs > 4) return false;
    if(nargs == 1 && (e->args[0]->kind == Expr::Call || e->args[0]->kind == Expr::Ident))
    {
        int sr = 0, sd = 0;
        if(ir_compile_mat(e->args[0], c, pr, &sr, &sd) && sd == dim)
        {
            *out_reg = sr;  /* matN(matN) is a no-op copy in eval_construct */
            *out_dim = dim;
            return true;
        }
    }

    int r[4] = { -1, -1, -1, -1 }, l[4] = { 0, 0, 0, 0 };
    int total = 0;
    for(int i = 0; i < nargs; ++i)
    {
        int li = 0;
        if(!ir_compile(e->args[(size_t) i], c, pr, &r[i], &li)) return false;
        if(li < 1 || li > 4) return false;
        l[i] = li;
        total += li;
    }
    const int midx = ir_new_mat(pr);
    if(midx < 0) return false;
    if(nargs == 1 && total == 1)
    {
        /* matN(scalar) is the identity matrix in eval_construct. */
        ir_push(pr, IR_MATCTOR, IR_MATBIT | midx, 0, 0, 0, 0, 0, 0);
        pr.code.back().k[0] = (float) dim;
        pr.code.back().k[1] = 1.0f;
        *out_reg = IR_MATBIT | midx;
        *out_dim = dim;
        return true;
    }
    if(total < dim * dim) return false;
    ir_push(pr, IR_MATCTOR, IR_MATBIT | midx, r[0], r[1], r[2], l[0], l[1], l[2]);
    pr.code.back().k[0] = (float) dim;
    pr.code.back().d = r[3];
    pr.code.back().ld = l[3];
    *out_reg = IR_MATBIT | midx;
    *out_dim = dim;
    return true;
}

/* ---- subexpression reuse -------------------------------------------------
 *
 * Instruction lists repeat themselves: every blur tap swizzles the same varying
 * and reads the same uniform, and a body re-reads the same matrices in several
 * statements.  A repeated pure expression reuses the register it was first
 * compiled into instead of being emitted again.
 *
 * Two rules keep the reuse honest: an expression that reads a body local is
 * never cached (a local gets written between statements), and a store to any
 * slot an entry read retires that entry, so reuse never crosses a write. */
static unsigned ir_hash_u(unsigned h, unsigned v)
{
    h ^= v + 0x9e3779b9u + (h << 6) + (h >> 2);
    return h;
}

static unsigned ir_expr_hash(const ExprPtr &e, int depth)
{
    if(!e || depth > 6) return 0x51ed270bu;
    unsigned h = ir_hash_u(0x51ed270bu, (unsigned) e->kind);
    switch(e->kind)
    {
        case Expr::Number: h = ir_hash_u(h, (unsigned) (long long) (e->number * 1024.0)); break;
        case Expr::Ident:  h = ir_hash_u(h, (unsigned) e->slot); break;
        case Expr::Binary: h = ir_hash_u(h, (unsigned) e->bin); break;
        case Expr::Unary:  h = ir_hash_u(h, (unsigned) e->un); break;
        case Expr::Call:   h = ir_hash_u(h, (unsigned) e->builtin); break;
        case Expr::Field:
            for(int i = 0; i < 4; ++i) h = ir_hash_u(h, (unsigned) (e->swz[i] + 1));
            break;
        default: break;
    }
    for(size_t i = 0; i < e->args.size(); ++i)
        h = ir_hash_u(h, ir_expr_hash(e->args[i], depth + 1));
    return h;
}

static bool ir_expr_same(const ExprPtr &a, const ExprPtr &b, int depth)
{
    if(a == b) return true;
    if(!a || !b || depth > 6) return false;
    if(a->kind != b->kind || a->bin != b->bin || a->un != b->un ||
       a->builtin != b->builtin) return false;
    if(a->kind == Expr::Ident && a->slot != b->slot) return false;
    if(a->kind == Expr::Number && a->number != b->number) return false;
    if(a->kind == Expr::Field)
        for(int i = 0; i < 4; ++i) if(a->swz[i] != b->swz[i]) return false;
    if(a->args.size() != b->args.size()) return false;
    for(size_t i = 0; i < a->args.size(); ++i)
        if(!ir_expr_same(a->args[i], b->args[i], depth + 1)) return false;
    return true;
}

/* Slots read by an expression; false when there are too many to track. */
static bool ir_expr_slots(const ExprPtr &e, int depth, int *slots, int *n)
{
    if(!e || depth > 6) return false;
    if(e->kind == Expr::Ident)
    {
        if(e->slot < 0) return false;
        for(int i = 0; i < *n; ++i) if(slots[i] == e->slot) return true;
        if(*n >= 8) return false;
        slots[(*n)++] = e->slot;
        return true;
    }
    for(size_t i = 0; i < e->args.size(); ++i)
        if(!ir_expr_slots(e->args[i], depth + 1, slots, n)) return false;
    return true;
}

static bool ir_slot_is_local(int slot)
{
    if(!g_ir_cur_locals) return false;
    const IrLocals &L = *g_ir_cur_locals;
    for(size_t i = 0; i < L.size(); ++i) if(L[i].first == slot) return true;
    return false;
}

static bool ir_cse_try(const ExprPtr &e, IrProg &pr, int *reg, int *lanes)
{
    if(pr.cse.empty()) return false;
    const unsigned h = ir_expr_hash(e, 0);
    for(size_t i = 0; i < pr.cse.size(); ++i)
    {
        const IrCseEnt &en = pr.cse[i];
        if(en.dead || en.hash != h) continue;
        if(!ir_expr_same(en.e, e, 0)) continue;
        *reg = en.reg;
        *lanes = en.lanes;
        return true;
    }
    return false;
}

static void ir_cse_insert(const ExprPtr &e, IrProg &pr, int reg, int lanes)
{
    if(reg < 0 || (reg & IR_MATBIT) != 0) return;
    if(reg >= IR_MAXREG || lanes < 1 || lanes > 4) return;
    if(pr.cse.size() >= 96) return;
    int slots[8];
    int n = 0;
    if(!ir_expr_slots(e, 0, slots, &n)) return;
    for(int i = 0; i < n; ++i) if(ir_slot_is_local(slots[i])) return;
    IrCseEnt en;
    en.hash = ir_expr_hash(e, 0);
    en.e = e;
    en.reg = reg;
    en.lanes = lanes;
    en.nslot = n;
    for(int i = 0; i < n; ++i) en.slots[i] = slots[i];
    for(size_t i = 0; i < pr.cse.size(); ++i)
        if(pr.cse[i].dead) { pr.cse[i] = en; return; }
    pr.cse.push_back(en);
}

/* A store invalidates every entry that read the slot. */
static void ir_cse_drop_slot(IrProg &pr, int slot)
{
    if(pr.cse.empty()) return;
    for(size_t i = 0; i < pr.cse.size(); ++i)
    {
        IrCseEnt &en = pr.cse[i];
        if(en.dead) continue;
        for(int j = 0; j < en.nslot; ++j)
            if(en.slots[j] == slot) { en.dead = true; break; }
    }
}

static bool ir_compile_raw(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_lanes);

static bool ir_cse_on()
{
    static const bool v = []() {
        const char *e = std::getenv("WEBGLANCE_GLSL_CSE");
        return !(e && e[0] == '0');
    }();
    return v;
}

static bool ir_compile(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_lanes)
{
    if(!e) return false;
    if(ir_cse_on() && ir_cse_try(e, pr, out_reg, out_lanes)) return true;
    if(!ir_compile_raw(e, c, pr, out_reg, out_lanes)) return false;
    if(ir_cse_on()) ir_cse_insert(e, pr, *out_reg, *out_lanes);
    return true;
}

static bool ir_compile_raw(const ExprPtr &e, RunCtx &c, IrProg &pr, int *out_reg, int *out_lanes)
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
            int n = 0;
            if(g_ir_cur_locals)
            {
                const IrLocals &L = *g_ir_cur_locals;
                for(size_t li = 0; li < L.size(); ++li)
                    if(L[li].first == e->slot) { n = L[li].second; break; }
            }
            if(n < 1 || n > 4)
            {
                const VType t = (*c.slots)[(size_t) e->slot].type;
                if(t != VType::Float && !type_is_vector(t)) return false;
                n = type_components(t);
            }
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
            if(bop == GB_MUL)
            {
                /* Matrix products stay inside the matrix class; a matrix times a
                 * vector produces an ordinary vecN register.  If neither operand
                 * is a matrix the expression simply falls through to the plain
                 * element-wise path below. */
                int m0 = 0, d0 = 0, m1 = 0, d1 = 0, vr = 0, vl = 0;
                if(ir_compile_mat(e->args[0], c, pr, &m0, &d0))
                {
                    if(ir_compile_mat(e->args[1], c, pr, &m1, &d1))
                    {
                        if(d0 != d1) return false;
                        const int midx = ir_new_mat(pr);
                        if(midx < 0) return false;
                        ir_push(pr, IR_MATMAT, IR_MATBIT | midx, m0, m1, 0, d0, 0, 0);
                        *out_reg = IR_MATBIT | midx;
                        *out_lanes = -d0;
                        return true;
                    }
                    if(ir_arg(e, 1, c, pr, &vr, &vl) && vl == d0)
                    {
                        const int dst = ir_new_reg(pr);
                        if(dst < 0) return false;
                        ir_push(pr, IR_MATVEC, dst, m0, vr, 0, d0, vl, 0);
                        *out_reg = dst;
                        *out_lanes = d0;
                        return true;
                    }
                    return false;
                }
                if(ir_compile_mat(e->args[1], c, pr, &m1, &d1) &&
                   ir_arg(e, 0, c, pr, &vr, &vl) && vl == d1)
                {
                    const int dst = ir_new_reg(pr);
                    if(dst < 0) return false;
                    ir_push(pr, IR_VECMAT, dst, vr, m1, 0, vl, d1, 0);
                    *out_reg = dst;
                    *out_lanes = d1;
                    return true;
                }
            }
            if(bop == GB_MUL)
            {
                /* Literal scaling: keep the constant inside the instruction
                 * rather than spending a register and an IR_CONST on it, and
                 * fold a weighted texture fetch into one IR_TEXW.  Blur and DOF
                 * taps are exactly this shape (offset times a constant, fetch
                 * times a weight). */
                const ExprPtr &A = e->args[0], &B = e->args[1];
                const bool litA = A && A->kind == Expr::Number;
                const bool litB = B && B->kind == Expr::Number;
                if(litA != litB)
                {
                    const ExprPtr &val = litA ? B : A;
                    const float k = (float) (litA ? A->number : B->number);
                    int r = 0, l = 0;
                    if(!ir_compile(val, c, pr, &r, &l)) return false;
                    if(l < 1 || l > 4) return false;
                    if(!pr.code.empty() && l == 4)
                    {
                        IrInst &last = pr.code.back();
                        if((last.op == IR_TEX2D || last.op == IR_TEXCUBE) && last.dst == r)
                        {
                            const bool cube = last.op == IR_TEXCUBE;
                            last.op = IR_TEXW;
                            last.k[1] = k;
                            last.k[2] = cube ? 1.0f : 0.0f;
                            *out_reg = r;
                            *out_lanes = 4;
                            return true;
                        }
                        if(last.op == IR_TEXOFF2 && last.dst == r)
                        {
                            /* Same idea for the offset form: the weight rides
                             * along in the fetch instead of a MULK. */
                            last.k[1] = k;
                            *out_reg = r;
                            *out_lanes = 4;
                            return true;
                        }
                    }
                    const int dst = ir_new_reg(pr);
                    if(dst < 0) return false;
                    ir_push(pr, IR_MULK, dst, r, 0, 0, l, 0, 0);
                    pr.code.back().k[0] = k;
                    *out_reg = dst;
                    *out_lanes = l;
                    return true;
                }
            }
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
        {
            const int bid = e->builtin;
            if(bid == GLB_mat2 || bid == GLB_mat3 || bid == GLB_mat4)
            {
                int mr = 0, md = 0;
                if(ir_compile_mat(e, c, pr, &mr, &md))
                {
                    *out_reg = mr;
                    *out_lanes = -md;
                    return true;
                }
                return false;
            }
            return ir_compile_call(e, c, pr, out_reg, out_lanes);
        }
        case Expr::Index:
        {
            /* matrix[i] is a column; the index has to be a literal. */
            if(e->args.size() < 2 || !e->args[0] || !e->args[1]) return false;
            int mr = 0, md = 0;
            if(!ir_compile_mat(e->args[0], c, pr, &mr, &md)) return false;
            if(e->args[1]->kind != Expr::Number) return false;
            const int ci = (int) e->args[1]->number;
            if(ci < 0 || ci >= md) return false;
            const int dst = ir_new_reg(pr);
            if(dst < 0) return false;
            ir_push(pr, IR_MATCOL, dst, mr, 0, 0, md, 0, 0);
            pr.code.back().k[0] = (float) ci;
            *out_reg = dst;
            *out_lanes = md;
            return true;
        }
        default:
            return false;
    }
}

/* Runs a compiled expression into `regs`.  Returns false when an operand type
 * no longer matches the compiled lane count. */
#define IRFAIL() do { return false; } while(0)

/* Lane arithmetic is done four lanes at a time.  GCC lowers this vector type to
 * SSE on x86 and to NEON on ARMv7, so the same source buys both targets; the
 * lane count is fixed at compile time and unused lanes are never read, so a
 * wide result writing noise into them is harmless. */
typedef float v4f __attribute__((vector_size(16)));
static inline v4f ir_v4(const float *p) { return *(const v4f *) p; }
static inline void ir_s4(float *p, v4f v) { *(v4f *) p = v; }
static inline v4f ir_splat(float x) { return (v4f) { x, x, x, x }; }

static bool ir_exec(const IrProg &pr, RunCtx &c, float (*__restrict regs)[4])
{
    const IrInst *__restrict code = pr.code.data();
    const int n = (int) pr.code.size();
    for(int i = 0; i < n; ++i)
    {
        const IrInst &in = code[i];
        /* Statement instructions address a register through `a` and carry
           dst = -1; only the expression form has a destination. */
        float *d = in.dst >= 0 ? regs[in.dst] : regs[0];
        switch(in.op)
        {
            case IR_CONST:
                d[0] = in.k[0];
                break;
            case IR_MOV:
            {
                ir_s4(d, ir_v4(regs[in.a]));
                break;
            }
            case IR_LOAD:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                const Value &v = (*c.slots)[(size_t) slot];
                if(!type_is_vector(v.type) && v.type != VType::Float) IRFAIL();
                const int have = type_components(v.type);
                if(have != in.la || have > 4) IRFAIL();
                for(int j = 0; j < have; ++j) d[j] = v.f[j];
                break;
            }
            case IR_ADD: case IR_SUB: case IR_MUL:
            {
                const v4f a = ir_v4(regs[in.a]);
                const v4f b = ir_v4(regs[in.b]);
                const v4f x = in.la == 1 ? ir_splat(a[0]) : a;
                const v4f y = in.lb == 1 ? ir_splat(b[0]) : b;
                ir_s4(d, in.op == IR_ADD ? x + y : in.op == IR_SUB ? x - y : x * y);
                break;
            }
            case IR_DIV:
            {
                /* Division keeps its per-lane zero guard, so it stays scalar. */
                const float *a = regs[in.a];
                const float *b = regs[in.b];
                const int na = in.la, nb = in.lb;
                const int nout = na > nb ? na : nb;
                for(int j = 0; j < nout; ++j)
                {
                    const float x = na == 1 ? a[0] : a[j];
                    const float y = nb == 1 ? b[0] : b[j];
                    d[j] = y == 0.0f ? 0.0f : x / y;
                }
                break;
            }
            case IR_NEG:
            {
                ir_s4(d, -ir_v4(regs[in.a]));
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
                if(in.k[3] != 0.0f)
                {
                    const float x = regs[in.a][0];
                    for(int j = 0; j < want; ++j) d[j] = x;
                    break;
                }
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
                if(at < want) IRFAIL();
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
                if(s <= 0.0f) { d[0] = 0.0f; if(in.op == IR_NORM) IRFAIL(); break; }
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
            case IR_MIN: case IR_MAX: case IR_POW: case IR_MOD:
            {
                const float *a = regs[in.a], *b = regs[in.b];
                const int na = in.la, nb = in.lb;
                const int nout = na > nb ? na : nb;
                for(int j = 0; j < nout; ++j)
                {
                    const float x = na == 1 ? a[0] : a[j];
                    const float y = nb == 1 ? b[0] : b[j];
                    d[j] = in.op == IR_MIN ? (x < y ? x : y) :
                           in.op == IR_MAX ? (x > y ? x : y) :
                           in.op == IR_MOD ? fm::mod_t(x, y) : fm::pow_t(x, y);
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
                if(span == 0.0f) IRFAIL();
                for(int j = 0; j < in.lc; ++j)
                {
                    float t = (x[j] - lo) / span;
                    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                    d[j] = t * t * (3.0f - 2.0f * t);
                }
                break;
            }
            case IR_MULK:
            {
                ir_s4(d, ir_v4(regs[in.a]) * ir_splat(in.k[0]));
                break;
            }
            case IR_TEX2D: case IR_TEXCUBE: case IR_TEXW:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                const int unit = (int) (*c.slots)[(size_t) slot].f[0];
                const float *uv = regs[in.a];
                float rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                const bool cube = in.op == IR_TEXCUBE || (in.op == IR_TEXW && in.k[2] != 0.0f);
                if(!cube)
                {
                    if(!c.sample) IRFAIL();
                    c.sample(c.sample_user, unit, uv[0], uv[1], rgba);
                }
                else
                {
                    if(!c.sample_cube) IRFAIL();
                    float dir[3] = {uv[0], uv[1], uv[2]};
                    c.sample_cube(c.sample_cube_user, unit, dir, rgba);
                }
                if(in.op == IR_TEXW)
                {
                    const float w = in.k[1];
                    for(int j = 0; j < 4; ++j) d[j] = rgba[j] * w;
                    break;
                }
                for(int j = 0; j < 4; ++j) d[j] = rgba[j];
                break;
            }
            case IR_TEXOFF2:
            {
                const int slot = (int) in.k[2];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                if(!c.sample) IRFAIL();
                const int unit = (int) (*c.slots)[(size_t) slot].f[0];
                float ox = 0.0f, oy = 0.0f;
                if(!ir_off_fetch((int) in.k[0], c, &ox)) IRFAIL();
                if(!ir_off_fetch((int) in.k[3], c, &oy)) IRFAIL();
                const float *uv = regs[in.a];
                float rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                c.sample(c.sample_user, unit, uv[0] + ox, uv[1] + oy, rgba);
                const float w = in.k[1];
                if(w != 0.0f) { for(int j = 0; j < 4; ++j) d[j] = rgba[j] * w; break; }
                for(int j = 0; j < 4; ++j) d[j] = rgba[j];
                break;
            }
            case IR_REFLECT:
            {
                const float *iv = regs[in.a], *nv = regs[in.b];
                const int dim = in.la;
                float dot = 0.0f;
                for(int j = 0; j < dim; ++j) dot += iv[j] * nv[j];
                for(int j = 0; j < dim; ++j) d[j] = iv[j] - 2.0f * dot * nv[j];
                break;
            }
            case IR_REFRACT:
            {
                const float *iv = regs[in.a], *nv = regs[in.b];
                const int dim = in.la;
                const float eta = regs[in.c][0];
                float dot = 0.0f;
                for(int j = 0; j < dim; ++j) dot += iv[j] * nv[j];
                const float k = 1.0f - eta * eta * (1.0f - dot * dot);
                for(int j = 0; j < dim; ++j) d[j] = 0.0f;
                if(k >= 0.0f)
                {
                    const float t = eta * dot + std::sqrt(k);
                    for(int j = 0; j < dim; ++j) d[j] = eta * iv[j] - t * nv[j];
                }
                break;
            }
            case IR_CROSS:
            {
                const float *a = regs[in.a], *b = regs[in.b];
                d[0] = a[1] * b[2] - a[2] * b[1];
                d[1] = a[2] * b[0] - a[0] * b[2];
                d[2] = a[0] * b[1] - a[1] * b[0];
                break;
            }
            case IR_DIST:
            {
                const float *a = regs[in.a], *b = regs[in.b];
                const int na = in.la, nb = in.lb;
                const int n = na > nb ? na : nb;
                float s = 0.0f;
                for(int j = 0; j < n; ++j)
                {
                    const float x = na == 1 ? a[0] : a[j];
                    const float y = nb == 1 ? b[0] : b[j];
                    s += (x - y) * (x - y);
                }
                d[0] = std::sqrt(s);
                break;
            }
            case IR_MATLOAD:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                const Value &v = (*c.slots)[(size_t) slot];
                if(!type_is_matrix(v.type)) IRFAIL();
                const int dim = v.type == VType::Mat2 ? 2 : v.type == VType::Mat3 ? 3 : 4;
                if(dim != in.la) IRFAIL();
                float *m = g_ir_mregs[in.dst & IR_MATIDX];
                for(int j = 0; j < dim * dim; ++j) m[j] = v.f[j];
                break;
            }
            case IR_MATCTOR:
            {
                const int dim = (int) in.k[0];
                const int nn = dim * dim;
                float *m = g_ir_mregs[in.dst & IR_MATIDX];
                for(int j = 0; j < 16; ++j) m[j] = 0.0f;
                if(in.k[1] != 0.0f)
                {
                    for(int j = 0; j < dim; ++j) m[j * dim + j] = 1.0f;
                    break;
                }
                int at = 0;
                const int src[4] = { in.a, in.b, in.c, in.d };
                const int len[4] = { in.la, in.lb, in.lc, in.ld };
                for(int s = 0; s < 4 && at < nn; ++s)
                {
                    if(src[s] < 0 || len[s] <= 0) continue;
                    const float *a = regs[src[s]];
                    for(int j = 0; j < len[s] && at < nn; ++j) m[at++] = a[j];
                }
                if(at < nn) IRFAIL();
                break;
            }
            case IR_MATVEC:
            {
                const float *m = g_ir_mregs[in.a & IR_MATIDX];
                const float *v = regs[in.b];
                const int dim = in.la;
                for(int row = 0; row < dim; ++row)
                {
                    float s = 0.0f;
                    for(int col = 0; col < dim; ++col) s += m[col * dim + row] * v[col];
                    d[row] = s;
                }
                break;
            }
            case IR_VECMAT:
            {
                const float *v = regs[in.a];
                const float *m = g_ir_mregs[in.b & IR_MATIDX];
                const int dim = in.lb;
                for(int col = 0; col < dim; ++col)
                {
                    float s = 0.0f;
                    for(int row = 0; row < dim; ++row) s += v[row] * m[col * dim + row];
                    d[col] = s;
                }
                break;
            }
            case IR_MATMAT:
            {
                const float *am = g_ir_mregs[in.a & IR_MATIDX];
                const float *bm = g_ir_mregs[in.b & IR_MATIDX];
                float *om = g_ir_mregs[in.dst & IR_MATIDX];
                const int dim = in.la;
                for(int col = 0; col < dim; ++col)
                    for(int row = 0; row < dim; ++row)
                    {
                        float s = 0.0f;
                        for(int kk = 0; kk < dim; ++kk) s += am[kk * dim + row] * bm[col * dim + kk];
                        om[col * dim + row] = s;
                    }
                break;
            }
            case IR_MATCOL:
            {
                const float *m = g_ir_mregs[in.a & IR_MATIDX];
                const int dim = in.la;
                const int col = (int) in.k[0];
                for(int j = 0; j < dim; ++j) d[j] = m[col * dim + j];
                break;
            }
            case IR_STLD:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                const Value &v = (*c.slots)[(size_t) slot];
                if(!type_is_vector(v.type) && v.type != VType::Float) IRFAIL();
                if(type_components(v.type) != in.la) IRFAIL();
                for(int j = 0; j < in.la; ++j) d[j] = v.f[j];
                break;
            }
            case IR_STST:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                Value &v = (*c.slots)[(size_t) slot];
                /* Slot types for locals are whatever the previous store left
                   there, so this writes the shape from the instruction rather
                   than trusting the slot - matching what Assign does. */
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j) v.f[j] = a[j];
                v.type = in.la == 1 ? VType::Float : in.la == 2 ? VType::Vec2 :
                         in.la == 3 ? VType::Vec3 : VType::Vec4;
                break;
            }
            case IR_STSW:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                Value &v = (*c.slots)[(size_t) slot];
                if(!type_is_vector(v.type)) IRFAIL();
                const int base = type_components(v.type);
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j)
                {
                    const int p = (int) in.k[1 + j];
                    if(p < 0 || p >= base) IRFAIL();
                    v.f[p] = a[j];
                }
                break;
            }
            case IR_STCLR:
            {
                const int slot = (int) in.k[0];
                if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) IRFAIL();
                (*c.slots)[(size_t) slot] = make_default((VType) (int) in.k[1]);
                break;
            }
            default:
                IRFAIL();
        }
    }
    return true;
}

/* ---- straight-line function bodies ------------------------------------------
 * A body whose statements are only declarations, assignments and expression
 * statements compiles into the same instruction list as the expressions it
 * contains, plus explicit load/store instructions.  Anything else (if/for/
 * while/discard/return, matrix or int locals, non-literal lvalues) makes the
 * whole body fall back to exec_stmt, so the win is limited to shaders that are
 * literally straight line code - which is exactly the tap-accumulation shape
 * that dominates blur and DOF passes. */

/* Local slots are not yet written when the body is compiled for the first
 * fragment, so their type cannot be read from the slot; the declaration is the
 * source of truth and it is recorded in `locals` as the body is walked. */

/* Re-runs the offset list only when one of the slots it reads has changed
 * value, so a uniform-driven offset costs one comparison per fragment and a
 * per-fragment one costs exactly what the unsplit expression cost. */
static bool ir_off_fetch(int idx, RunCtx &c, float *out)
{
    if(idx < 0) { *out = 0.0f; return true; }
    if(idx >= (int) g_ir_offs.size()) return false;
    IrOff &o = g_ir_offs[(size_t) idx];
    bool stale = !o.valid;
    for(int s = 0; !stale && s < o.nslots; ++s)
    {
        const int sl = o.slots[s];
        if(!c.slots || sl < 0 || sl >= (int) c.slots->size()) return false;
        const float *f = (*c.slots)[(size_t) sl].f;
        if(f[0] != o.last[s][0] || f[1] != o.last[s][1] ||
           f[2] != o.last[s][2] || f[3] != o.last[s][3]) stale = true;
    }
    if(stale)
    {
        if(!ir_exec(*o.sub, c, g_ir_offregs)) return false;
        o.val = g_ir_offregs[o.root][0];
        for(int s = 0; s < o.nslots; ++s)
        {
            const int sl = o.slots[s];
            if(!c.slots || sl < 0 || sl >= (int) c.slots->size()) return false;
            const float *f = (*c.slots)[(size_t) sl].f;
            for(int j = 0; j < 4; ++j) o.last[s][j] = f[j];
        }
        o.valid = true;
    }
    *out = o.val;
    return true;
}

static int ir_slot_lanes(int slot, RunCtx &c, const IrLocals &locals)
{
    for(size_t i = 0; i < locals.size(); ++i)
        if(locals[i].first == slot) return locals[i].second;
    if(!c.slots || slot < 0 || slot >= (int) c.slots->size()) return -1;
    const VType t = (*c.slots)[(size_t) slot].type;
    if(!type_is_vector(t) && t != VType::Float) return -1;
    return type_components(t);
}

static bool ir_store_lvalue(const ExprPtr &lhs, IrProg &pr, RunCtx &c, const IrLocals &locals,
                            int reg, int lanes)
{
    if(!lhs || reg < 0) return false;
    if(lhs->kind == Expr::Ident)
    {
        if(lhs->slot < 0 || !c.slots || lhs->slot >= (int) c.slots->size()) return false;
        if(ir_slot_lanes(lhs->slot, c, locals) != lanes) return false;
        ir_push(pr, IR_STST, -1, reg, 0, 0, lanes, 0, 0);
        pr.code.back().k[0] = (float) lhs->slot;
        ir_cse_drop_slot(pr, lhs->slot);
        return true;
    }
    if(lhs->kind == Expr::Field && lhs->args[0] && lhs->args[0]->kind == Expr::Ident)
    {
        if(lhs->swz[0] < 0) return false;
        int n = 0;
        for(int i = 0; i < 4; ++i)
        {
            if(lhs->swz[i] < 0) break;
            ++n;
        }
        const int slot = lhs->args[0]->slot;
        if(slot < 0 || !c.slots || slot >= (int) c.slots->size()) return false;
        const int base = ir_slot_lanes(slot, c, locals);
        if(base < 1 || base > 4) return false;
        if(n < 1 || n > 4 || n != lanes) return false;
        for(int i = 0; i < n; ++i)
            if(lhs->swz[i] >= base) return false;
        ir_push(pr, IR_STSW, -1, reg, 0, 0, n, 0, 0);
        pr.code.back().k[0] = (float) slot;
        for(int i = 0; i < n; ++i) pr.code.back().k[1 + i] = (float) lhs->swz[i];
        return true;
    }
    return false;
}

static bool ir_load_lvalue(const ExprPtr &lhs, IrProg &pr, RunCtx &c, const IrLocals &locals,
                           int *out_reg, int *out_lanes)
{
    if(!lhs) return false;
    int sr = 0, sl = 0;
    if(lhs->kind == Expr::Ident)
    {
        if(lhs->slot < 0 || !c.slots || lhs->slot >= (int) c.slots->size()) return false;
        const int n = ir_slot_lanes(lhs->slot, c, locals);
        if(n < 1 || n > 4) return false;
        const int dst = ir_new_reg(pr);
        if(dst < 0) return false;
        ir_push(pr, IR_STLD, dst, 0, 0, 0, n, 0, 0);
        pr.code.back().k[0] = (float) lhs->slot;
        *out_reg = dst;
        *out_lanes = n;
        return true;
    }
    if(!ir_compile(lhs, c, pr, &sr, &sl)) return false;
    if(sl < 1 || sl > 4) return false;
    *out_reg = sr;
    *out_lanes = sl;
    return true;
}

static bool ir_body_warn_on()
{
    static const bool v = [](){ return std::getenv("WEBGLANCE_GLSL_IR_BODYWARN") != nullptr; }();
    return v;
}

#define IRB(x, ln) do { if(ir_body_warn_on()) std::fprintf(stderr, "[ir-body] %s line=%d\n", x, ln); return false; } while(0)

static bool ir_compile_body(const StmtPtr &body, RunCtx &c, IrProg &pr, IrLocals &locals)
{
    if(!body || body->kind != Stmt::Block) return false;
    for(size_t si = 0; si < body->stmts.size(); ++si)
    {
        const StmtPtr &s = body->stmts[si];
        if(!s) continue;
        switch(s->kind)
        {
            case Stmt::Empty:
                continue;
            case Stmt::Block:
                /* A nested block adds no runtime scope (slots are link-time),
                   so it can be flattened into the same instruction list. */
                if(!ir_compile_body(s, c, pr, locals)) return false;
                break;
            case Stmt::Decl:
            {
                const VType t = type_from_name(s->type);
                if(type_is_matrix(t) || t == VType::Int || t == VType::Bool ||
                   t == VType::Sampler) return false;
                const int want = type_components(t);
                for(size_t i = 0; i < s->vars.size(); ++i)
                {
                    const int slot = i < s->var_slots.size() ? s->var_slots[i] : -1;
                    if(slot < 0 || !c.slots || slot >= (int) c.slots->size()) return false;
                    if(!s->vars[i].second)
                    {
                        /* make_default: without this a slot left over from the
                           previous fragment would carry over. */
                        locals.push_back(std::make_pair(slot, want));
                        ir_push(pr, IR_STCLR, -1, 0, 0, 0, 0, 0, 0);
                        pr.code.back().k[0] = (float) slot;
                        pr.code.back().k[1] = (float) (int) t;
                        continue;
                    }
                    int r = 0, l = 0;
                    if(!ir_compile(s->vars[i].second, c, pr, &r, &l)) IRB("decl-rhs", s->line);
                    if(l != want) IRB("decl-lanes", s->line);
                    locals.push_back(std::make_pair(slot, want));
                    
                    ir_push(pr, IR_STST, -1, r, 0, 0, l, 0, 0);
                    pr.code.back().k[0] = (float) slot;
                    ir_cse_drop_slot(pr, slot);
                }
                break;
            }
            case Stmt::ExprStmt:
            {
                if(!s->expr) IRB("exprstmt-null", s->line);
                int r = 0, l = 0;
                if(!ir_compile(s->expr, c, pr, &r, &l)) IRB("exprstmt-compile", s->line);
                break;
            }
            case Stmt::Assign:
            {
                if(!s->lhs || !s->expr) IRB("assign-null", s->line);
                int rr = 0, rl = 0;
                if(!ir_compile(s->expr, c, pr, &rr, &rl)) IRB("assign-rhs", s->line);
                if(s->op_id == 0)
                {
                    if(!ir_store_lvalue(s->lhs, pr, c, locals, rr, rl)) IRB("assign-store", s->line);
                    break;
                }
                const int bop = s->op_id - 1;
                const int irop = bop == GB_ADD ? IR_ADD : bop == GB_SUB ? IR_SUB :
                                 bop == GB_MUL ? IR_MUL : bop == GB_DIV ? IR_DIV :
                                 bop == GB_MOD ? IR_MOD : -1;
                if(irop < 0) return false;
                int lr = 0, ll = 0;
                if(!ir_load_lvalue(s->lhs, pr, c, locals, &lr, &ll)) IRB("assign-loadlhs", s->line);
                int n = 0;
                if(!ir_binary_lanes(ll, rl, &n) || n > 4) IRB("assign-lanes", s->line);
                const int dst = ir_new_reg(pr);
                if(dst < 0) return false;
                ir_push(pr, irop, dst, lr, rr, 0, ll, rl, 0);
                if(!ir_store_lvalue(s->lhs, pr, c, locals, dst, n)) IRB("assign-storecmp", s->line);
                break;
            }
            default:
                return false;
        }
    }
    return !pr.code.empty();
}

/* Where the instructions actually go: prints a per-op count for one compiled
 * body.  Useful when a page is arithmetic bound and it is not obvious which
 * operation to attack next. */
static void ir_op_histogram(const IrProg &pr)
{
    static const char *kNames[] = {
        "const", "load", "mov", "add", "sub", "mul", "div", "neg", "swz", "ctor",
        "dot", "norm", "len", "abs", "min", "max", "clamp", "mix", "sqrt", "rsqrt",
        "pow", "sin", "cos", "exp2", "log2", "floor", "ceil", "step", "smooth",
        "tex2d", "texcube", "mulk", "texw", "texoff2", "matload", "matctor",
        "matvec", "vecmat", "matmat", "matcol", "refract", "reflect", "cross",
        "dist", "mod", "stld", "stst", "stsw", "stclr" };
    int cnt[64];
    for(int i = 0; i < 64; ++i) cnt[i] = 0;
    for(size_t i = 0; i < pr.code.size(); ++i) ++cnt[pr.code[i].op & 63];
    std::fprintf(stderr, "[glsl-ops] n=%zu regs=%d:", pr.code.size(), pr.nreg);
    for(int i = 0; i < 64; ++i)
        if(cnt[i]) std::fprintf(stderr, " %s=%d", i < (int) (sizeof(kNames) / sizeof(kNames[0]) )
                     ? kNames[i] : "?", cnt[i]);
    std::fprintf(stderr, "\n");
}

static bool ir_body_program(const StmtPtr &body, RunCtx &c, IrProg &pr)
{
    IrLocals locals;
    const IrLocals *prev = g_ir_cur_locals;
    g_ir_cur_locals = &locals;
    const bool ok = ir_compile_body(body, c, pr, locals);
    g_ir_cur_locals = prev;
    if(ok && std::getenv("WEBGLANCE_GLSL_IR_OPS")) ir_op_histogram(pr);
    return ok;
}
static bool ir_run_body(const StmtPtr &body, RunCtx &c)
{
    if(!ir_on() || !body) return false;
    if(body->ir_state < 0) return false;
    if(body->ir_state == 0)
    {
        IrProg *pr = new IrProg();
        if(ir_body_program(body, c, *pr))
        {
            body->ir = (void *) pr;
            body->ir_state = 1;
        }
        else
        {
            delete pr;
            body->ir_state = -1;
            ++g_ir_stat.body_miss;
            return false;
        }
    }
    IrProg *pr = (IrProg *) body->ir;
    if(!pr) return false;
    static float regs[IR_MAXREG][4] __attribute__((aligned(16)));
    if(!ir_exec(*pr, c, regs))
    {
        /* A partial run is harmless: the caller replays the whole body through
           exec_stmt, which recomputes every slot it may have touched. */
        ++g_ir_stat.bail;
        return false;
    }
    ++g_ir_stat.body_run;
    return true;
}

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
    static float regs[IR_MAXREG][4] __attribute__((aligned(16)));
    if(!ir_exec(*pr, c, regs))
    {
        ++g_ir_stat.bail;
        return false;
    }
    ++g_ir_stat.run;
    if((g_ir_stat.run & 0x3fff) == 0) ir_report_stats();
    const int lanes = pr->lanes;
    if(lanes <= 0)
    {
        /* Matrix result: copy the 16-float register back into a Value. */
        const int dim = -lanes;
        Value mv = make_mat(dim);
        const float *m = g_ir_mregs[pr->root & IR_MATIDX];
        for(int j = 0; j < dim * dim; ++j) mv.f[j] = m[j];
        *out = mv;
        return true;
    }
    Value v = (lanes == 1) ? make_float(regs[pr->root][0]) : make_vec(lanes);
    for(int j = 0; j < lanes && j < 4; ++j) v.f[j] = regs[pr->root][j];
    *out = v;
    return true;
}

static void ir_report_stats()
{
    if(!std::getenv("WEBGLANCE_GLSL_IR_STATS")) return;
    std::fprintf(stderr, "[glsl-ir] compiled=%lld fastpath=%lld miss=%lld bail=%lld"
                         " body=%lld body_miss=%lld\n",
                 g_ir_stat.ok, g_ir_stat.run, g_ir_stat.miss, g_ir_stat.bail,
                 g_ir_stat.body_run, g_ir_stat.body_miss);
}

/* Prints coverage once at exit, so a single page run reports how much of its
 * fragment/vertex code actually reached the fast path. */
struct IrStatDump
{
    ~IrStatDump() { ir_report_stats(); }
};
static IrStatDump g_ir_stat_dump;
