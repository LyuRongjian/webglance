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
    IR_MULK, IR_TEXW,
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
};

static float g_ir_mregs[IR_MAXMAT][16];

struct IrStat { long long ok = 0, miss = 0, run = 0, bail = 0, body_run = 0, body_miss = 0; };
static IrStat g_ir_stat;
static void ir_report_stats();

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
                const float *a = regs[in.a];
                for(int j = 0; j < in.la; ++j) d[j] = a[j];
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
                const float *a = regs[in.a];
                const float k = in.k[0];
                for(int j = 0; j < in.la; ++j) d[j] = a[j] * k;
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
    static const bool v = [](){ return std::getenv("ZCAT_GLSL_IR_BODYWARN") != nullptr; }();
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

static bool ir_body_program(const StmtPtr &body, RunCtx &c, IrProg &pr)
{
    IrLocals locals;
    const IrLocals *prev = g_ir_cur_locals;
    g_ir_cur_locals = &locals;
    const bool ok = ir_compile_body(body, c, pr, locals);
    g_ir_cur_locals = prev;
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
    static float regs[IR_MAXREG][4];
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
    static float regs[IR_MAXREG][4];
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
    if(!std::getenv("ZCAT_GLSL_IR_STATS")) return;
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
