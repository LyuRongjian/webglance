/*
 * gles_zcat.cpp 閳ユ柡鈧?娴?ZCat 娑撳搫绨抽惃鍕暆閸?GLES 2.0 / 3.x 鐎圭偟骞囬妴? *
 * 鐟曞棛娲?gl32.h 娑擃厼鍙忛柈?358 娑擃亜鍙嗛崣锝忕幢閸忔湹鑵戦弽绋跨妇鐠у嫭绨?/ 缂佹ê鍩?/ 缁惧湱鎮?/ FBO
 * 鐠ф壆婀＄€圭偟娈?CPU 閺佺増宓佹稉?ZCat 鏉烆垰鍘滈弽鍜冪礉閸忔湹缍戦崗銉ュ經娑撻缚绻庢导鐓庣杽閻滅増鍨ㄩ崡鐘辩秴閵? * 閺堫剛绱拠鎴濆礋閸忓啩绗夐崠鍛儓 PortableGL閿涘奔绡冩稉宥夋懠閹恒儰瀵岀粙瀣碍閵? */
#define KHRONOS_STATIC 1
#include "gles_zcat.h"
#include "zcat.h"
#include "../glsl_eval.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

/* 透视校正的每像素除法用一个近似倒数替掉：rcp 指令 + 一次牛顿迭代，
 * 相对误差 ~1e-6，颜色上是看不出来的，但省掉一次真正的除法。
 * 非 x86（比如 RV1106 的 Cortex-A7）先退回精确除法，之后可以换 NEON vrecpe。 */
#if defined(__SSE__)
#include <xmmintrin.h>
#endif
/* 统计落地路径：覆盖写 vs 真混色。只有 ZCAT_COUNT_STORE 打开时才计。 */

/* 8x8 tile depth summary for an early "whole tile already nearer" test.
 * mn/mx/n are kept only for pixels actually written this frame; n>=64 means
 * every pixel of the tile has a real depth, so mx is a true upper bound and
 * a triangle whose nearest depth is still behind mx+1 can skip the tile. */
struct ZHiZ { unsigned short mn; unsigned short mx; unsigned char n; };
static std::vector<ZHiZ> g_hiz;
static int g_hiz_tw = 0, g_hiz_th = 0, g_hiz_w = 0, g_hiz_h = 0;
static bool g_hiz_dirty = true;
static const char *s_hiz_env = std::getenv("ZCAT_HIZ");
static bool s_hiz_on = s_hiz_env ? (s_hiz_env[0] != '0') : false;static long long g_stat_cover_px = 0;
static long long g_stat_blend_px = 0;

static inline float rcp_fast(float x)
{
#if defined(__SSE__)
    __m128 v = _mm_set_ss(x);
    __m128 r = _mm_rcp_ss(v);
    r = _mm_mul_ss(r, _mm_sub_ss(_mm_set_ss(2.0f), _mm_mul_ss(v, r)));
    return _mm_cvtss_f32(r);
#else
    return 1.0f / x;
#endif
}
/* ???? rsqrt ?? sqrt + ????:?????????? 4~6 ????,
 * ??? Cortex-A7 ?? VFP ???,?? vrsqrte + ?????????
 * ?? ~1e-7,? 8bit ??????? */
static inline float rsqrt_fast(float x)
{
#if defined(__SSE__)
    __m128 v = _mm_set_ss(x);
    __m128 r = _mm_rsqrt_ss(v);
    r = _mm_mul_ss(r, _mm_sub_ss(_mm_set_ss(1.5f),
        _mm_mul_ss(_mm_mul_ss(_mm_set_ss(0.5f), v), _mm_mul_ss(r, r))));
    return _mm_cvtss_f32(r);
#else
    return 1.0f / std::sqrt(x);
#endif
}

/* ?????????,?????????(??? "nl > 1e-6f ??" ??)? */
static inline void norm3_fast(float v[3])
{
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if(l2 > 1e-12f)
    {
        float r = rsqrt_fast(l2);
        v[0] *= r; v[1] *= r; v[2] *= r;
    }
}

/* pow ? exp2/log2:??????? pow,libm ? powf ? A7 ????????,
 * exp2f/log2f ???????????? 8bit,????????? */
static inline float pow_fast(float base, float e)
{
    if(base <= 0.0f) return 0.0f;
    return std::exp2(e * std::log2(base));
}

/* 璇婃柇妯″紡锛歓CAT_PAINTER=1 鍏抽棴鎵€鏈夋繁搴︽祴璇曪紝閫€鍖栦负鎸夋彁浜ら『搴忚鐩栫殑
 * Zdog 寮忕敾瀹剁畻娉曪紱ZCAT_FRAME_STATS=1 鍦ㄦ瘡娆￠鑹?clear 鏃舵墦鍗板抚闂撮殧銆?*/
/* 旧的 Zdog 风格伪造分支（压扁投影、整对象单色椭圆块、丢大面片交给底色、
 * 卡通收边、每 draw 一个颜色种子）属于"逐页修 sample"阶段留下的债。
 * 它们的取色与投影都会让画面偏离真实着色器语义，所以改成编译期开关：
 * 默认 0，运行期任何环境变量都打不开；要考古时用 -DZCAT_LEGACY_ZDOG=1 重新编译。 */
#ifndef ZCAT_LEGACY_ZDOG
#define ZCAT_LEGACY_ZDOG 0
#endif

static bool painter_mode()
{
    static int v = -1;
    if(v < 0) v = std::getenv("ZCAT_PAINTER") ? 1 : 0;
    return v == 1;
}

/* 鐜寮€鍏崇殑缁熶竴璇绘硶锛氬瓨鍦ㄤ笖涓嶆槸 "0"/"no"/"false" 鎵嶇畻寮€锛岃繖鏍?ZCAT_ZDOG=0
 * 鐪熺殑鑳藉叧鎺夛紙姝ゅ墠鍙湅 getenv 鏄惁涓?NULL锛?0" 涔熶細琚綋鎴愬紑锛夈€?*/
static bool env_flag_on(const char *name)
{
    const char *s = std::getenv(name);
    if(!s || !s[0]) return false;
    if(s[0] == '0' && s[1] == '\0') return false;
    if((s[0] == 'n' || s[0] == 'N') && (s[1] == 'o' || s[1] == 'O')) return false;
    if((s[0] == 'f' || s[0] == 'F') && (s[1] == 'a' || s[1] == 'A')) return false;
    return true;
}

/* 璇婃柇妯″紡锛歓CAT_FLAT=1 鏃朵繚鐣欏師椤甸潰鍜屽師鍑犱綍锛屽彧鎶婄汗鐞?鍏夌収鐗囧厓
 * 鍘嬫垚鏈夐檺鑹查樁鐨勫钩娑傚杈瑰舰锛涙繁搴︽祴璇曚粛鐒朵繚鐣欍€傜敤鏉ヨ瀵?鎵佸钩 shape"
 * 鐗堟湰锛屼笉鏀圭ず渚?HTML/JS銆?
 *
 * 娉ㄦ剰锛氬師鏉ヨ繖閲岀敤 std::getenv 鍒?ZCAT_ZDOG锛屽彧鐪嬪彉閲忓湪涓嶅湪銆佷笉鐪嬪€硷紝
 * 浜庢槸 ZCAT_ZDOG=0 鏃跺钩娑備緷鐒舵槸鎵撳紑鐨?鈥斺€?鎵€鏈?鎹㈠洖鍘熺敓绾圭悊"鐨勬祴璇曞叾瀹?
 * 閮借繕鍦ㄨ壊鍧楁ā寮忛噷璺戯紝鐢婚潰褰撶劧鏄敊鐨勩€傛敼鐢?env_flag_on 鍚庡紑鍏冲€兼墠鐢熸晥銆?*/
static bool flat_mode()
{
    static int v = -1;
    if(v < 0) v = env_flag_on("ZCAT_FLAT") ? 1 : 0;
    return v == 1;
}

static bool zdog_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0) v = env_flag_on("ZCAT_ZDOG") ? 1 : 0;
    return v == 1;
}

/* 褰㈢姸灞傚紑鍏筹細涓€涓?draw 鐨勬瘡涓€绨囧帇鎴愪竴涓き鍦嗚壊鍧楋紙Zdog 鐨?鍦?shape"瑙傛劅锛夈€?
 * 榛樿寮€ 鈥斺€?鐢ㄦ埛鍦?娌℃湁 3D 寮曟搸灏卞埆纭敾涓夎"杩欐潯涓婃媿鏉胯蛋 Zdog 褰㈢姸灞傦細
 * 鐞冧綋灏辫鏄竴涓甫鏄庢殫鐨勫渾锛岃€屼笉鏄嚑鍗佺墖鎷煎嚭鏉ョ殑澶氶潰浣撱€?
 * ZCAT_ZDOG_BLOB=0 閫€鍥為€愪笁瑙掑舰骞虫秱锛堟兂瑕佷綆妯￠潰鐗囨劅鏃剁敤锛夈€?*/
static bool zdog_blob_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0) v = (std::getenv("ZCAT_ZDOG_BLOB") && !env_flag_on("ZCAT_ZDOG_BLOB")) ? 0 : 1;
    return v == 1;
}

/* 鍗￠€氭。寮€鍏筹細Zdog 绾㈡埧瀛愰偅绉?鏁村潡骞宠壊 + 涓€涓渾"鐨勮鎰熴€?
 * 鍏虫帀妞悆/鐞冮潰鏄庢殫銆佸叧鎺夐€愪笁瑙掑舰闈㈢墖鏄庢殫锛屾暣绨囧彧鍑轰竴鍧楀钩鑹诧紱
 * 璺宠繃鏁村睆鑳屾櫙鏉匡紙姘撮潰銆佹笎鍙樺箷甯冿級鍜屽嚑鍗佸儚绱犵殑姘旀场/鍏夌偣锛堢粏灏忓姩鐢伙級銆?
 * ZCAT_ZDOG_CARTOON=0 鍏虫帀銆?*/
static bool zdog_cartoon_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0)
    {
        const char *s = std::getenv("ZCAT_ZDOG_CARTOON");
        v = (s && env_flag_on("ZCAT_ZDOG_CARTOON")) ? 1 : 0;
    }
    return v == 1;
}

/* 鍗曡壊寮€鍏筹細閫愪笁瑙掑舰骞虫秱鏃堕鑹蹭竴寰嬪彇鏈?draw 鐨勪富鑹诧紝涓嶅啀閫愪笁瑙掑舰閲囨牱璐村浘锛?
 * 浜庢槸鍚屼竴鐗╀綋鏄暣鏁翠竴鍧楅鑹诧紝鍙墿娉曠嚎鏄庡害鍒嗘。鐨勯潰鐗囧樊寮?鈥斺€?
 * 杩欐鏄?Zdog 鐨勮鎰燂細澶ц壊鍧?+ 娓呮櫚杞粨銆俍CAT_ZDOG_FLAT=0 鎭㈠閫愪笁瑙掑舰鍙栬壊銆?*/
static bool zdog_flat_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0)
    {
        /* 榛樿鍏筹細杩欐槸 Zdog 鑹插潡瑙傜殑寮€鍏筹紝寮€鐫€绛変簬"閫愪笁瑙掍笉閲囨牱璐村浘銆佸彧鍙?draw
         * 涓昏壊"锛屽厜鏍呭悗绔鏈夌殑璐村浘缁嗚妭锛堥奔韬枒绾广€佺鐭崇汗鐞嗭級鍏ㄤ涪銆?
         * 瑕?Zdog 鑹插潡蹇呴』鏄惧紡 ZCAT_ZDOG_FLAT=1銆?*/
        v = env_flag_on("ZCAT_ZDOG_FLAT") ? 1 : 0;
    }
    return v == 1;
}

/* 澶ч潰绉綆楗卞拰骞崇墖锛堟按闈€佸湴鏉裤€佺伆缃┿€佸ぉ绌洪潰锛夎烦杩囧紑鍏筹紝榛樿寮€銆?
 * 杩欑被闈㈢墖鍦ㄥ綋鍓嶈瑙掍笅瑕嗙洊寰堝ぇ涓€鐗囥€侀鑹插張鍑犱箮娌℃湁鑹茬浉锛屽钩娑傚悗灏辨槸涓€鍧?
 * 鐩栦綇鍗婁釜澶╃┖鐨勭伆楗笺€傝烦杩囧畠锛屼氦缁?glClear 鐨勭珫鍚戞笎鍙樺綋搴曡壊鏇村儚 Zdog銆?
 * ZCAT_ZDOG_SKIPGRAY=0 淇濈暀瀹冧滑锛堟兂鐪嬫竻鍏ㄩ儴鍑犱綍鏃剁敤锛夈€?*/
static bool zdog_skipgray_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0)
    {
        /* 榛樿鍏筹細杩欐槸"鎶婂ぇ鐏伴潰鐗囦涪鎺夈€佷氦缁欏簳鑹叉笎鍙?鐨?Zdog 鎵嬫硶锛涘湪鍏夋爡鍚庣
         * 寮€鐫€浼氭妸姘撮潰鍜屾捣搴曟暣鐗囧悆鎺夈€傞渶瑕佹椂 ZCAT_ZDOG_SKIPGRAY=1銆?*/
        v = env_flag_on("ZCAT_ZDOG_SKIPGRAY") ? 1 : 0;
    }
    return v == 1;
}

/* 浼?3D 鐨勫急閫忚鍙傝€冩繁搴︼細鐢ㄥ浐瀹氱殑鈥滃钩鍧囩浉鏈鸿窛绂烩€濅唬鏇块€愰《鐐?w锛?
 * 杩戝涓嶅啀鏀惧ぇ銆佽繙澶勪笉鍐嶇缉灏忥紝淇濈暀鐩告満鏃嬭浆鍜屾瀯鍥俱€俍CAT_ZDOG_K 鍙皟銆?*/
static float zdog_depth_ref()
{
    static float k = -1.0f;
    if(k < 0) {
        const char *s = std::getenv("ZCAT_ZDOG_K");
        k = s ? (float) std::atof(s) : 55.0f;
        if(k < 1.0f) k = 55.0f;
    }
    return k;
}

static float zdog_mix()
{
    static float m = -1.0f;
    if(m < 0) {
        const char *s = std::getenv("ZCAT_ZDOG_ORTHO");
        m = s ? (float) std::atof(s) : 0.30f;
        if(m < 0.0f) m = 0.0f;
        if(m > 1.0f) m = 1.0f;
    }
    return m;
}

static void zdog_ndc(const float clip[4], float &nx, float &ny)
{
    if(zdog_mode()) {
        float k = zdog_depth_ref();
        float px = clip[0] / clip[3];
        float py = clip[1] / clip[3];
        float ox = clip[0] / k;
        float oy = clip[1] / k;
        float mix = zdog_mix();
        nx = ox * mix + px * (1.0f - mix);
        ny = oy * mix + py * (1.0f - mix);
    } else {
        nx = clip[0] / clip[3];
        ny = clip[1] / clip[3];
    }
}

using mini_ele::zcat::Framebuffer;
using mini_ele::zcat::Painter;
using mini_ele::zcat::Target;

namespace
{

struct ZBuffer
{
    std::vector<unsigned char> data;
    GLenum usage = GL_STATIC_DRAW;
};

struct ZTexture
{
    int width = 0;
    int height = 0;
    bool ever_bound = false;
    GLenum internal_format = GL_RGBA;
    GLenum format = GL_RGBA;
    GLenum type = GL_UNSIGNED_BYTE;
    std::vector<unsigned char> data;
    /* 绔嬫柟浣撹创鍥撅細鍏潰鍚勫瓨涓€浠姐€傛鍓?glTexImage2D 鐩存帴鎷掓敹 CUBE_MAP 闈紝
     * 浜庢槸 6 寮?skybox 鍥句竴寮犻兘娌¤繘鏉ワ紝samplerCube 鍙兘"鎷挎渶鍚庝竴闈㈠綋鏁村紶澶╃┖"锛?
     * 澶╃┖/鐜荤拑/楸煎弽灏勫叏鏄敊鐨勩€?*/
    bool is_cube = false;
    /* 3D 贴图（GLES 3.x）：depth 层，数据按 w*h*depth 顺序拼在 data 里。
     * 光栅器目前只采样 2D/Cube，3D 层先保证 API 与存储语义正确，供
     * 通用着色路径后续按 z 切片取层。 */
    int depth = 0;
    std::vector<unsigned char> faces[6];
    int face_w[6] = {0, 0, 0, 0, 0, 0};
    int face_h[6] = {0, 0, 0, 0, 0, 0};
    /* Mip chain(level 1..N),RGBA8 ????;level 0 ?? data? */
    struct ZMip { int w = 0; int h = 0; std::vector<unsigned char> data; };
    std::vector<ZMip> mips;
    GLint min_filter = GL_LINEAR;
    GLint mag_filter = GL_LINEAR;
    GLint wrap_s = GL_REPEAT;
    GLint wrap_t = GL_REPEAT;
};

struct ZAttrib
{
    GLuint     buffer = 0;
    GLint      size = 4;
    GLenum     type = GL_FLOAT;
    GLboolean  normalized = GL_FALSE;
    GLsizei    stride = 0;
    const void *pointer = nullptr;
    bool       enabled = false;
    GLuint     divisor = 0;
    /* 常量顶点属性：数组关闭时用它（glVertexAttrib4f 这一族）。ES3 规范里
     * 这个值是 index 级状态，和 VAO 一起保存，所以放在这里而不是全局表。 */
    float      cval[4] = {0.0f, 0.0f, 0.0f, 1.0f};
};

struct ZVao
{
    std::map<GLuint, ZAttrib> attribs;
    GLuint element_buffer = 0;
};

struct ZShader
{
    GLenum type = 0;
    std::string source;
    bool compiled = false;
};

struct ZUniform
{
    int comps = 1;
    std::vector<float> elems;   /* ?? uniform ?????(size*comps) */
    std::string name;
    GLenum type = GL_FLOAT;
    int size = 1;
    GLint location = 0;
    float f[4] = {0, 0, 0, 0};
    GLint i[4] = {0, 0, 0, 0};
    float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    /* 名字里是否含 color/colour：链接时算一次，避免 glUniform4f 每个 draw 都重建
     * std::string 再做 tolower 和 find（每帧几千次堆分配）。1=是 0=否 -1=未算 */
    int name_color = -1;
};

struct ZActiveAttrib
{
    std::string name;
    GLint size = 1;
    GLenum type = GL_FLOAT;
    GLint location = 0;
};

/* 鐗囧厓鐫€鑹茶鍒掞細鎶婁竴涓?鑳借鍑烘潵"鐨?fragment shader 鎶樻垚鍑犱釜鍥犲瓙鐩镐箻銆?
 * 杩欐槸杩戜技鐫€鑹插櫒鐨勭浜屾 鈥斺€?绗竴姝ュ彧浼?浠庢簮鐮侀噷鎶犵涓€涓?vec4() 瀛楅潰閲?锛?
 * 杩?gl_FragColor = uniform 閮芥帴涓嶄綇銆傝繖閲屾敮鎸佷笁绉嶅洜瀛愶細
 *   1 uniform锛坴ec3/vec4锛?  2 varying锛堢洰鍓嶅彧璁?uv 涓€绉嶆彃鍊硷級   3 texture2D(閲囨牱鍣? 鍧愭爣)
 * 鍙"鍗曚竴 gl_FragColor 璧嬪€硷紝涓斿彸杈规槸杩欏嚑绉嶅洜瀛愮浉涔?锛屽叾浣欎竴寰嬩笉鏀寔銆佽蛋鑰佽矾銆?*/
struct ZFragFactor
{
    int         kind = 0; /* 0 鏃犳晥 1 uniform 2 varying 3 texture2D */
    std::string name;     /* 鍥犲瓙鍚嶏細uniform/varying */
    std::string sampler;  /* texture2D 鐨勯噰鏍峰櫒鍚?*/
    std::string coord;    /* texture2D 鐨勫潗鏍?varying 鍚?*/
    int         uidx = -1; /* kind==1 鏃?p.uniforms 涓殑涓嬫爣锛涘缓璁″悗涓€娆℃€цВ鏋?*/
};

struct ZFragPlan
{
    int          state = -1; /* -1 鏈В鏋?0 涓嶆敮鎸?1 鏀寔 */
    int          count = 0;
    ZFragFactor  f[3];
};

struct ZProgram
{
    std::vector<GLuint> shaders;
    bool linked = false;
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float mvp[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<ZUniform> uniforms;
    mutable std::vector<ZActiveAttrib> attribs;
    mutable bool attribs_cached = false;
    mutable ZFragPlan frag;
    int green_to_blue = -1;
    int adds_two_textures = -1;
    int blur9 = -1;
    int separable = 0;      /* glProgramParameteri(GL_PROGRAM_SEPARABLE) 记录 */
    std::string frag_out;   /* 片元着色器第一个 out 变量名，链接时缓存，供 GetFragDataLocation */
    mini_ele::GlslProgram *glsl = nullptr;
    std::vector<int> glsl_uni_off;
    int glsl_uni_floats = 0;    /* 着色器分类判定在链接时算一次并缓存：这些函数要扫全部 shader 源码，
     * 以前每个 draw 都重扫一遍（aquarium 615 draw × 5 次扫几十 KB 源码）。 */
    int c_point_light = -1;   /* program_point_light */
    int c_tdl_lit = -1;       /* program_tdl_lit */
    int c_env_reflect = -1;   /* program_env_reflect */
    int c_shadow_write = -1;  /* program_shadow_write */
    int c_shadow_read = -1;   /* program_shadow_read */
};

/* 从片元着色器源码里取第一个 `out tvN name;` 的名字。
 * 链接时缓存到 ZProgram：glDeleteShader 之后源码就不可读了，
 * glCreateShaderProgramv 也会立刻删掉临时 shader。 */
static std::string es3_scan_out_name(const std::string &src)
{
    for(size_t p = src.find("out ");
        p != std::string::npos;
        p = src.find("out ", p + 1))
    {
        size_t q = p + 4;
        while(q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        /* 先吃掉类型词（vec4 / float / ivec4 ...），再取变量名 */
        size_t t = q;
        while(t < src.size() && (std::isalnum((unsigned char) src[t]) || src[t] == '_')) ++t;
        if(t == q) continue;
        q = t;
        while(q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        size_t e = q;
        while(e < src.size() && (std::isalnum((unsigned char) src[e]) || src[e] == '_')) ++e;
        if(e > q) return src.substr(q, e - q);
    }
    return std::string();
}

struct ZRenderbuffer
{
    int width = 0;
    int height = 0;
    GLenum format = GL_RGBA4;
};

struct ZFramebuffer
{
    GLuint texture = 0;
    GLuint depth_texture = 0;
    GLuint renderbuffer = 0;
    GLuint depth_renderbuffer = 0;
    int width = 0;
    int height = 0;
    /* 绔嬫柟浣撹创鍥惧仛娓叉煋鐩爣鏃讹紝璁板綍鎸傜殑鏄摢涓€闈紱-1 琛ㄧず鏅€?2D 璐村浘銆?*/
    int texture_face = -1;
    Framebuffer fb;
    /* 深度缓冲按目标隔离：每个 FBO 自己留一份，切走时存回、切回时恢复。
     * 以前全引擎只有一份 g_ctx.lit_depth，FBO 和主画布尺寸相同时（例如
     * dynamic-cubemap-lower-res 的 256x256 画布 + 256x256 立方体贴图）会共用，
     * 主画布会沿用最后一张立方体面的深度，整屏 z-fail 成黑屏。 */
    std::vector<unsigned short> lit_depth;
    /* Coarse shading state for this offscreen colour target: the step it was
       shaded at, and whether the pixels still need expanding. */
    int  rs_step = 0;
    bool rs_dirty = false;
};

struct ZGles
{
    bool ready = false;
    int width = 0;
    int height = 0;

    Framebuffer default_fb;
    Painter painter;
    /* 妞ゅ墎鍋ｉ崗澶屽弾鐠侯垰绶為惃鍕缁?16 娴ｅ秵绻佹惔锔剧处閸愯绱辨稉?Painter 閻ㄥ嫮鏁剧€瑰爼妲﹂崚妤€鍨庡鈧敍?     * 閸欘亜婀Λ鈧ù瀣煂 pointLight 妞嬪孩鐗搁惃鍕侀崹瀣絻閼规彃娅掗弮璺烘儙閻劊鈧?*/
    std::vector<unsigned short> lit_depth;
    /* 褰撳墠甯ф瘡涓儚绱?宸茬粡琚?Zdog 闈㈢墖瑕嗙洊"鐨勬爣璁帮細0 琛ㄧず杩樻槸娓呭睆搴曡壊銆?
     * 鏈変簡瀹冿紝杈圭紭鍍忕礌鍙湪绗竴娆¤鐩栨椂涓庡簳鑹叉贩鍚堬紝涔嬪悗鐢遍偦闈㈠疄鑹茶ˉ婊★紝
     * 閬垮厤浣庡垎杈ㄧ巼涓嬪悓涓€鐗囪壊鍧楄鍙嶅鍗婇€忔槑鍖栥€佽秺鍙犺秺娣°€?*/
    /* 主画布（默认帧缓冲）自己的深度缓冲；与各 FBO 的按目标切换，见 ZFramebuffer::lit_depth。 */
    std::vector<unsigned short> default_lit_depth;
    std::vector<unsigned char> cov_acc;

    GLint viewport[4] = {0, 0, 0, 0};
    float clear_color[4] = {0, 0, 0, 1};
    float clear_depth = 1.0f;
    bool depth_test = false;
    bool blend = false;
    GLenum blend_src = GL_ONE;
    GLenum blend_dst = GL_ZERO;
    bool cull_face = false;
    bool depth_mask = true;
    bool scissor_test = false;
    int  scissor_box[4] = {0, 0, 0, 0};   /* GL ??:x, y, w, h(????) */
    bool stencil_test = false;
    bool rasterizer_discard = false;
    GLenum depth_func = GL_LEQUAL;
    GLenum front_face = GL_CCW;
    GLboolean color_mask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};

    GLuint next_id = 1;
    GLuint current_program = 0;
    int    instance_count = 0;   /* >1 表示当前处在 glDraw*Instanced 的实例循环里 */
    GLuint bound_array_buffer = 0;
    GLuint bound_element_buffer = 0;
    GLuint bound_framebuffer = 0;
    GLuint last_read_framebuffer = 0;
    GLuint bound_renderbuffer = 0;
    GLuint bound_texture[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    /* 绔嬫柟浣撹创鍥炬湁鐙珛鐨勭粦瀹氱偣锛圙L_TEXTURE_CUBE_MAP锛夈€傚師鏉ュ彧璁?2D锛?
     * tdl 缁?skybox 鐨勮皟鐢ㄨ褰?INVALID_ENUM 涓㈡帀锛? 涓潰灏卞啓杩涗簡鍒殑瀵硅薄銆?*/
    GLuint bound_cube[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    GLuint active_texture = 0;
    GLuint current_vao = 0;
    GLenum last_error = GL_NO_ERROR;

    std::unordered_map<GLuint, ZBuffer> buffers;
    std::unordered_map<GLuint, ZTexture> textures;
    std::unordered_map<GLuint, ZShader> shaders;
    std::unordered_map<GLuint, ZProgram> programs;
    std::unordered_map<GLuint, ZVao> vaos;
    std::unordered_map<GLuint, ZRenderbuffer> renderbuffers;
    std::unordered_map<GLuint, ZFramebuffer> framebuffers;

    std::vector<unsigned char> rgba;
};

static ZGles &ctx();

/* -------- 闈欐€佸眰缂撳瓨锛圸CAT_STATIC锛?--------
 * 鎶?姣忓抚鍏抽敭杈撳叆瀹屽叏涓€鑷?鐨?draw 鐩存帴璺宠繃锛屽彧閲嶇敾鐪熸鍦ㄥ彉鐨勶紙aquarium
 * 閲屽氨鏄偅 40 鏉￠奔锛夈€傚垽鎹槸"program + 绱㈠紩 + 鍏ㄩ儴 uniform 鍊?鐨勬寚绾硅繛缁?
 * N 甯т笉鍙?鈥斺€?uniform 閲屽惈 mm锛堟ā鍨嬭鍥剧煩闃碉級锛屾墍浠ラ奔鍦ㄦ父灏卞垽鍔ㄦ€侊紝鑳屾櫙
 * 鏉?澶栧３鍒ら潤鎬侊紱姘磋崏鑻ユ湁 time uniform 鍦ㄥ彉锛屼篃浼氬垽鍔ㄦ€侊紝涓嶄細琚鍐汇€?
 * 闈欐€侀儴鍒嗙殑缁撴灉杩炲悓棰滆壊涓庝袱濂楁繁搴﹀浘涓€璧风紦瀛橈紝甯歌甯ф暣鍧楄创鍥炪€?
 * 姣?g_static_period 甯у仛涓€娆?鍙敾闈欐€?鐨勯噸寤哄抚锛岃甯ф妸涓婁竴娆＄殑瀹屾暣鐢婚潰
 * 璐村洖鏄剧ず锛屾墍浠ヤ笉浼氱己涓€甯ч奔銆?
 * 浠ｄ环锛氳鍒ら潤鎬佺殑閭ｅ眰涓嶅啀閫愬抚鏇存柊锛岃繖涓€灞傚唴鐨勫井瑙傚姩鐢讳細鍋?鈥斺€?鍗?鍑犱箮
 * 涓嶅姩鐨勭洿鎺ュ仛鎴愰潤姝?鐨勫彇鑸嶏紝鍙敤 ZCAT_STATIC=0 鍏虫帀銆?
 */
static int static_mode()
{
    static int v = -1;
    /* 榛樿鍏抽棴锛氬彧鏈?鐩告満闈欐 + 澶ч儴鍒嗙墿浠堕潤姝?鐨勯〉闈㈡墠鎴愮珛銆傚儚 aquarium
     * 杩欑鐩告満缁曡鐨勫満鏅紝鎵€鏈夌墿浣撳湪灞忓箷涓婂叾瀹炰竴鐩村湪鍔紝鍐荤粨浼氳鐢婚潰鍗′綇
     * 鏃ц瑙掋€傝鐢ㄥ氨鏄惧紡 ZCAT_STATIC=1銆?*/
    if(v < 0) { const char *e = std::getenv("ZCAT_STATIC"); v = (e && e[0] == '1') ? 1 : 0; }
    return v;
}
static int static_min_streak()
{
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("ZCAT_STATIC_N");
        v = e ? std::atoi(e) : 90;
        if(v <= 0) v = 90;
    }
    return v;
}
static int static_period()
{
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("ZCAT_STATIC_P");
        v = e ? std::atoi(e) : 300;
        if(v < 2) v = 300;
    }
    return v;
}

struct ZStaticMark { unsigned long long key = 0; int n = 0; };
static std::vector<ZStaticMark> g_dmark;
static int g_draw_idx = 0;
static bool g_static_pass = false;              /* 鏈抚鏄噸寤哄抚锛氬彧鐢婚潤鎬?*/
static std::vector<uint32_t> g_static_px;       /* 闈欐€佸眰棰滆壊 */
static std::vector<unsigned short> g_static_zb; /* 闈欐€佸眰鐢诲闃熷垪娣卞害 */
static std::vector<unsigned short> g_static_lit;/* 闈欐€佸眰椤剁偣鍏夌収娣卞害 */
static std::vector<uint32_t> g_last_full_px;    /* 涓婁竴娆＄殑瀹屾暣鐢婚潰 */
static int g_static_w = 0, g_static_h = 0;
static bool g_static_valid = false;
static bool g_static_pass_next = false;
static bool g_last_full_ok = false;
static int g_static_frame = 0;
static int g_last_rebuild_frame = 0;
static long long g_static_skipped = 0, g_static_frames = 0;

/* 鎸囩汗锛歱rogram + 绱㈠紩瑙勬ā涓庨噰鏍?+ mm锛堟ā鍨嬭鍥撅級鐭╅樀銆?
 * 鍙彇杩欎笁鏍凤細閬嶅巻鍏ㄩ儴 uniform 鏃㈣吹鍙堜笉绋筹紙鏈缃Ы浣嶅拰閫愬抚閲嶇畻鐨勪复鏃跺€奸兘浼?
 * 鎶栧姩锛夛紝鑰?mm 姝ｅソ鏄?杩欎釜鐗╀綋杩欎竴甯ф憜鍦ㄥ摢"鐨勫敮涓€鏈夋晥鍒ゆ嵁鈥斺€旈奔鍦ㄦ父锛宮m 鍙橈紝
 * 鍒ゅ姩鎬侊紱鑳屾櫙鏉?姘磋崏涓嶅姩锛宮m 涓嶅彉锛屽垽闈欐€併€?*/
static unsigned long long draw_fingerprint(GLuint prog, const std::vector<GLuint> &indices,
                                           const float *mm)
{
    unsigned long long h = 1469598103934665603ull;
    auto mix = [&h](unsigned long long v) { h ^= v; h *= 1099511628211ull; };
    mix((unsigned long long) prog);
    mix((unsigned long long) indices.size());
    size_t n = indices.size();
    if(n) { mix(indices[0]); mix(indices[n / 2]); mix(indices[n - 1]); }
    if(mm)
        for(int k = 0; k < 16; ++k)
            /* 閲忓寲鍒?1/64锛氱煩闃甸€愬抚閲嶇畻浼氭湁鏋佸皬鐨勬诞鐐规姈鍔紝4096 鐨勭簿搴︿細鎶?
             * 瀹屽叏涓嶅姩鐨勭墿浣撲篃鍒ゆ垚"鍙樹簡"銆?*/
            mix((unsigned long long) (unsigned int) (mm[k] * 64.0f));
    return h;
}

/* WebGL 濮ｅ繋閲?canvas 娑撯偓娑擃亙绗傛稉瀣瀮閿涙稒绁寸拠?App 娴犲秴褰查柅姘崇箖 zglCreateContext 娴ｈ法鏁ゆ妯款吇娑撳﹣绗呴弬鍥モ偓? * current 閻劎鍤庣粙瀣湰闁劍瀵氶柦鍫礉gl* 閸忋儱褰涢崷銊ㄧ箻閸忋儲妞傜紒鎴濈暰閸掓澘缍嬮崜宥勭瑐娑撳鏋冮妴?*/
thread_local ZGles *g_ptr = nullptr;
thread_local zgl_context *g_current_handle = nullptr;

static void ensure_init();

static ZGles &ctx()
{
    if(!g_ptr)
    {
        /* 濞屸剝妯夊蹇撶紦娑撳﹣绗呴弬鍥ㄦ娣囨繄鏆€閸樼喐娼甸惃鍕櫩閸掓繂顫愰崠鏍у弳閸欙綇绱濋柆鍨帳閻欘剛鐝?smoke 閻╁瓨甯寸拫?gl* 瀹曗晜绨濋妴?*/
        static thread_local ZGles fallback;
        g_ptr = &fallback;
        ensure_init();
    }
    return *g_ptr;
}

#define g_ctx ctx()

/* 姣忔 glDraw* 褰撴垚涓€涓€滅墿浣撯€濓紝缁?Zdog 骞虫秱鑹蹭竴涓ǔ瀹氱瀛愶紱
 * 鍚屼竴 draw 閲岀殑涓夎褰㈠叡浜竴涓腑闂磋壊銆?*/
static unsigned long long g_zdog_draw_seq = 0;
static unsigned long long g_zdog_object_seed = 0;

static long long g_prof_tris = 0;
static long long g_prof_draws = 0;
static long long g_prof_pixels = 0;
static long long g_prof_passed = 0;
static long long g_prof_box_px = 0;
static long long g_prof_iter_px = 0;
static long long g_prof_cov_rej = 0;
/* 关掉深度测试做对照（ZCAT_NODEPTH=1）：衡量深度缓冲访问的真实代价 */
static const bool s_nodepth = std::getenv("ZCAT_NODEPTH") != nullptr;
static double g_prof_tex_ms = 0.0;
static double g_prof_lit_ms = 0.0;
/* 整个 draw_primitive 的墙钟时间（含顶点装配、裁剪、分块、光照），
 * 用来把"GL 侧总时间"和页面 tick 总时间对比，判断瓶颈是在引擎还是 JS。 */
static double g_prof_draw_ms = 0.0;
/* draw_primitive 入口到三角循环开始的那一段（program 分类、纹理选择、mvp、属性查找） */
static double g_prof_pre_ms = 0.0;
/* 涓€甯у唴鏄惁宸茬粡鐢ㄨ儗鏅澘/澶╃┖骞崇墖鐨勫钩鍧囪壊閾鸿繃搴曘€?*/
static bool g_zdog_bg_done = false;

static bool prof2_on()
{
    static int v = -1;
    if(v < 0) v = std::getenv("ZCAT_PROFILE2") ? 1 : 0;
    return v == 1;
}

struct ProfAcc
{
    double &acc;
    std::chrono::steady_clock::time_point t0;
    bool on;
    explicit ProfAcc(double &a) : acc(a), on(prof2_on())
    {
        if(on) t0 = std::chrono::steady_clock::now();
    }
    ~ProfAcc()
    {
        if(on) acc += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
    }
};

static void ensure_init()
{
    if(g_ctx.ready) return;
    g_ctx.width = g_ctx.height = 1;
    g_ctx.default_fb.resize(1, 1);
    g_ctx.default_fb.clear(0u);
    g_ctx.viewport[0] = g_ctx.viewport[1] = 0;
    g_ctx.viewport[2] = g_ctx.viewport[3] = 1;
    g_ctx.painter.configure(false, false, true);
    g_ctx.ready = true;
}

static Target make_target(int width, int height, uint32_t *pixels)
{
    Target t;
    t.width = width;
    t.height = height;
    t.pixels = pixels;
    t.rshift = 24;
    t.gshift = 16;
    t.bshift = 8;
    t.ashift = 0;
    t.viewport[0] = g_ctx.viewport[0];
    t.viewport[1] = g_ctx.viewport[1];
    t.viewport[2] = g_ctx.viewport[2];
    t.viewport[3] = g_ctx.viewport[3];
    t.depth_test = g_ctx.depth_test;
    t.blend = g_ctx.blend;
    t.blend_src = g_ctx.blend_src;
    t.blend_dst = g_ctx.blend_dst;
    return t;
}

static Target target()
{
    if(g_ctx.bound_framebuffer)
    {
        auto it = g_ctx.framebuffers.find(g_ctx.bound_framebuffer);
        if(it != g_ctx.framebuffers.end() && it->second.width > 0 && it->second.height > 0)
        {
            if(it->second.fb.pixels.size() != (size_t) it->second.width * (size_t) it->second.height)
                it->second.fb.resize(it->second.width, it->second.height);
            return make_target(it->second.width, it->second.height, it->second.fb.pixels.data());
        }
        Target empty;
        return empty;
    }
    return make_target(g_ctx.width, g_ctx.height, g_ctx.default_fb.pixels.data());
}

static Target target_for_framebuffer(GLuint framebuffer)
{
    if(!framebuffer) return make_target(g_ctx.width, g_ctx.height, g_ctx.default_fb.pixels.data());
    auto it = g_ctx.framebuffers.find(framebuffer);
    if(it == g_ctx.framebuffers.end() || it->second.width <= 0 || it->second.height <= 0)
    {
        Target empty;
        return empty;
    }
    if(it->second.fb.pixels.size() != (size_t) it->second.width * (size_t) it->second.height)
        it->second.fb.resize(it->second.width, it->second.height);
    return make_target(it->second.width, it->second.height, it->second.fb.pixels.data());
}

static void sync_framebuffer_texture(ZFramebuffer &f)
{
    if(!f.texture) return;
    auto tit = g_ctx.textures.find(f.texture);
    if(tit == g_ctx.textures.end()) return;
    ZTexture &tex = tit->second;
    if(f.width <= 0 || f.height <= 0) return;
    if(f.fb.pixels.size() != (size_t) f.width * (size_t) f.height) f.fb.resize(f.width, f.height);
    /* 绔嬫柟浣撹创鍥鹃潰鍋氭覆鏌撶洰鏍囷細缁撴灉鍥炲～鍒?tex.faces[face]锛宻amplerCube 鎵嶉噰寰楀埌銆?*/
    if(std::getenv("ZCAT_DEBUG_CUBE"))
    {
        static std::vector<int> s_pairs;
        int key = (int) f.texture_face;
        if(std::find(s_pairs.begin(), s_pairs.end(), key) == s_pairs.end())
        {
            s_pairs.push_back(key);
            std::fprintf(stderr, "[cube-sync] tex=%u is_cube=%d face=%d %dx%d px=%zu\n",
                         f.texture, tex.is_cube ? 1 : 0, f.texture_face, f.width, f.height,
                         f.fb.pixels.size());
        }
    }
    if(tex.is_cube && f.texture_face >= 0 && f.texture_face < 6)
    {
        size_t need = (size_t) f.width * (size_t) f.height * 4;
        if(tex.face_w[f.texture_face] != f.width || tex.face_h[f.texture_face] != f.height ||
           tex.faces[f.texture_face].size() < need)
        {
            tex.face_w[f.texture_face] = f.width;
            tex.face_h[f.texture_face] = f.height;
            tex.faces[f.texture_face].assign(need, 0);
        }
        unsigned char *dstf = tex.faces[f.texture_face].data();
        Target srcf = make_target(f.width, f.height, f.fb.pixels.data());
        for(size_t i = 0; i < f.fb.pixels.size(); ++i)
        {
            unsigned char r, g2, b, a;
            srcf.unpack(f.fb.pixels[i], &r, &g2, &b, &a);
            dstf[i * 4 + 0] = r;
            dstf[i * 4 + 1] = g2;
            dstf[i * 4 + 2] = b;
            dstf[i * 4 + 3] = a;
        }
        if(std::getenv("ZCAT_DEBUG_CUBE"))
        {
            static int s_facepx_n = 0;
            if(s_facepx_n < 24)
            {
                ++s_facepx_n;
                size_t nz = 0;
                for(size_t k = 0; k < f.fb.pixels.size(); ++k) if(f.fb.pixels[k]) ++nz;
                size_t midc = ((size_t) (f.height / 2) * (size_t) f.width + (size_t) (f.width / 2)) * 4;
                if(midc + 3 < need)
                    std::fprintf(stderr, "[cube-sync-px] face=%d dst0=%d,%d,%d,%d mid=%d,%d,%d,%d nz=%zu\n",
                                 f.texture_face, dstf[0], dstf[1], dstf[2], dstf[3],
                                 dstf[midc], dstf[midc + 1], dstf[midc + 2], dstf[midc + 3], nz);
                else
                    std::fprintf(stderr, "[cube-sync-px] face=%d dst0=%d,%d,%d,%d mid=na nz=%zu\n",
                                 f.texture_face, dstf[0], dstf[1], dstf[2], dstf[3], nz);
            }
        }
        return;
    }
    if(tex.width != f.width || tex.height != f.height ||
       tex.data.size() < (size_t) f.width * (size_t) f.height * 4)
    {
        tex.width = f.width;
        tex.height = f.height;
        tex.data.assign((size_t) f.width * (size_t) f.height * 4, 0);
    }
    Target src = make_target(f.width, f.height, f.fb.pixels.data());
    unsigned char *dst = tex.data.data();
    for(size_t i = 0; i < f.fb.pixels.size(); ++i)
    {
        unsigned char r, g2, b, a;
        src.unpack(f.fb.pixels[i], &r, &g2, &b, &a);
        dst[i * 4 + 0] = r;
        dst[i * 4 + 1] = g2;
        dst[i * 4 + 2] = b;
        dst[i * 4 + 3] = a;
    }
}

static void rscale_resolve(Target &t);

static void flush()
{
    if(!g_ctx.ready) return;
    Target t = target();
    if(t.pixels) g_ctx.painter.flush(t);
    rscale_resolve(t);
}

/* Coarse raster for boards without a 3D GPU: shade one fragment per
   s_rscale x s_rscale block on the default framebuffer and expand the block when
   the frame is read back. Default 1 keeps the exact full-resolution behaviour. */
static bool  g_rs_dirty = true;
static double g_rs_resolve_ms = 0.0;
static double g_prof_vs_ms = 0.0;   /* vertex-shader share of the draw time */
static int    g_rs_last_step = 0;    /* step the frame just resolved was shaded at */
static int    g_rs_prev_step = 0;    /* step the previous measurement was shaded at */
static double g_rs_prev_ms = -1.0;
static bool   g_rs_sat = false;      /* climbing the step stopped paying off */
static int g_rs_step_frame = 0;        /* step actually used by the current frame */
static int g_rs_auto = 3;              /* current step used by ZCAT_RSCALE=0 */
static double g_rs_draw_ms = 0.0;      /* shaded+raster time since the last adapt */
static int g_rs_frame = 0;

static double rs_target_ms()
{
    static double v = -1.0;
    if(v < 0.0)
    {
        const char *e = std::getenv("ZCAT_RS_TARGET");
        v = e ? std::atof(e) : 120.0;   /* 0 disables the adaptive controller */
        if(v < 0.0) v = 0.0;
    }
    return v;
}

static int rscale_value()
{
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("ZCAT_RSCALE");
        v = e ? std::atoi(e) : 0;   /* 0 = adaptive (default), 1 = off */
        if(v < 0) v = 0;
        if(v > 16) v = 16;
    }
    return v;
}

static int rscale_factor(const Target &t)
{
    const int v = rscale_value();
    if(v > 0) return v;
    if(rs_target_ms() > 0.0) return g_rs_auto;
    const double px = (double) t.width * (double) t.height;
    if(px >= 1200000.0) return 4;
    if(px >= 300000.0) return 3;
    if(px >= 120000.0) return 2;
    return 1;
}

static bool rscale_target(const Target &t)
{
    return rscale_factor(t) > 1 && t.pixels != nullptr;
}

/* Offscreen targets take their step ceiling from their own area: a 256x256
   shadow or cube face must not be shaded at the 720p adaptive step. */
static int rscale_area_factor(const Target &t)
{
    const double px = (double) t.width * (double) t.height;
    if(px >= 1200000.0) return 4;
    if(px >= 300000.0) return 3;
    if(px >= 120000.0) return 2;
    return 1;
}

static int rscale_step(const Target &t)
{
    const int s = rscale_factor(t);
    if(!t.pixels || t.pixels == g_ctx.default_fb.pixels.data()) return s;
    const int a = rscale_area_factor(t);
    return s < a ? s : a;
}

static ZFramebuffer *fb_from_pixels(const uint32_t *px)
{
    if(!px) return nullptr;
    for(auto &kv : g_ctx.framebuffers)
        if(kv.second.fb.pixels.data() == px) return &kv.second;
    return nullptr;
}

static void rscale_note_coarse(const Target &t, int rs)
{
    if(t.pixels && t.pixels != g_ctx.default_fb.pixels.data())
    {
        if(ZFramebuffer *f = fb_from_pixels(t.pixels))
        {
            f->rs_step = rs;
            f->rs_dirty = true;
        }
        return;
    }
    g_rs_step_frame = rs;
    g_rs_dirty = true;
}

static bool rscale_bilinear()
{
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("ZCAT_RSB");
        v = e ? (std::atoi(e) ? 1 : 0) : 1;
    }
    return v != 0;
}

static inline uint32_t rs_blend(uint32_t a, uint32_t b, uint32_t k1, uint32_t k2)
{
    uint32_t lo = (((a & 0x00FF00FFu) * k1) + ((b & 0x00FF00FFu) * k2)) >> 4;
    uint32_t hi = ((((a >> 8) & 0x00FF00FFu) * k1) + (((b >> 8) & 0x00FF00FFu) * k2)) >> 4;
    return (lo & 0x00FF00FFu) | ((hi & 0x00FF00FFu) << 8);
}

/* Bilinear upsample of the coarse sample grid. Rows are gathered once up
   front so later writes to the destination cannot feed back into samples. */
static void rscale_resolve_bilinear(Target &t, int s)
{
    const int w = t.width, h = t.height;
    const int sw = (w + s - 1) / s, sh = (h + s - 1) / s;
    std::vector<uint32_t> grid((size_t) sw * (size_t) sh);
    for(int gy = 0; gy < sh; ++gy)
    {
        const int sy = gy * s < h ? gy * s : h - 1;
        const uint32_t *src = t.pixels + (size_t) sy * (size_t) w;
        uint32_t *row = &grid[(size_t) gy * (size_t) sw];
        for(int c = 0; c < sw; ++c) row[c] = src[c * s < w ? c * s : w - 1];
    }
    std::vector<uint32_t> tmp((size_t) sw);
    for(int py = 0; py < h; ++py)
    {
        const int gy0 = py / s;
        const int gy1 = gy0 + 1 < sh ? gy0 + 1 : gy0;
        const int ky = gy1 == gy0 ? 0 : ((py - gy0 * s) * 16) / s;
        const uint32_t *r0 = &grid[(size_t) gy0 * (size_t) sw];
        const uint32_t *r1 = &grid[(size_t) gy1 * (size_t) sw];
        const uint32_t k1y = (uint32_t) (16 - ky), k2y = (uint32_t) ky;
        for(int c = 0; c < sw; ++c) tmp[c] = rs_blend(r0[c], r1[c], k1y, k2y);
        uint32_t *dst = t.pixels + (size_t) py * (size_t) w;
        for(int px = 0; px < w; ++px)
        {
            const int c0 = px / s;
            const int c1 = c0 + 1 < sw ? c0 + 1 : c0;
            const int kx = c1 == c0 ? 0 : ((px - c0 * s) * 16) / s;
            dst[px] = rs_blend(tmp[c0], tmp[c1], (uint32_t) (16 - kx), (uint32_t) kx);
        }
    }
}

static void rscale_adapt()
{
    const double target = rs_target_ms();
    if(target <= 0.0 || rscale_value() > 0) return;
    ++g_rs_frame;
    if(g_rs_frame < 3) return;                  /* ignore load-time frames */
    /* Saturation: the last climb quadrupled the sampled area yet draw time
       barely moved, so this page is bound by vertices, setup or host work
       rather than by fragments.  Climbing further would only blur the picture,
       so step back to the last good step and stop climbing. */
    if(g_rs_prev_ms > 0.0 && g_rs_last_step > g_rs_prev_step && g_rs_draw_ms > g_rs_prev_ms * 0.75)
    {
        g_rs_sat = true;
        if(g_rs_auto > g_rs_prev_step) g_rs_auto = g_rs_prev_step;
        g_rs_prev_ms = -1.0;
        g_rs_prev_step = g_rs_last_step;
    }
    else
    {
        g_rs_prev_step = g_rs_last_step;
        g_rs_prev_ms = g_rs_draw_ms;
    }
    if(g_rs_sat && g_rs_draw_ms < target * 0.55) g_rs_sat = false;
    if(g_rs_sat) { g_rs_frame = 0; return; }
    if(g_rs_draw_ms > target * 1.2)
    {
        if(g_rs_auto < 16) ++g_rs_auto;
        g_rs_frame = 0;
    }
    else if(g_rs_draw_ms < target * 0.55)
    {
        if(g_rs_auto > 1) --g_rs_auto;
        g_rs_frame = 0;
    }
}

static void rscale_resolve(Target &t)
{
    /* Expand with the step the frame was actually shaded at: the controller may
       have changed the step since the last draw, and a mismatched grid would
       mix stale texels into the output. */
    ZFramebuffer *fb = fb_from_pixels(t.pixels);
    int  s = 0;
    bool dirty = false;
    if(fb) { s = fb->rs_step; dirty = fb->rs_dirty; }
    else if(t.pixels && t.pixels == g_ctx.default_fb.pixels.data()) { s = g_rs_step_frame; dirty = g_rs_dirty; }
    if(!dirty) return;
    if(s <= 1) s = rscale_step(t);
    if(s <= 1 || !t.pixels)
    {
        if(fb) { fb->rs_dirty = false; fb->rs_step = 0; }
        else { g_rs_dirty = false; g_rs_step_frame = 0; }
        return;
    }
    const auto rs_t0 = std::chrono::high_resolution_clock::now();
    struct RsScope { std::chrono::high_resolution_clock::time_point t0; ~RsScope() {
        g_rs_resolve_ms += std::chrono::duration<double, std::milli>(
            std::chrono::high_resolution_clock::now() - t0).count(); } } rs_scope{rs_t0};
    g_rs_dirty = false;
    g_rs_last_step = s;
    g_rs_step_frame = 0;
    if(fb) { fb->rs_dirty = false; fb->rs_step = 0; }
    if(rscale_bilinear())
    {
        rscale_resolve_bilinear(t, s);
        return;
    }
    const int w = t.width, h = t.height;
    if(w <= 0 || h <= 0) return;
    for(int py = 0; py < h; ++py)
    {
        const int sy = (py / s) * s;
        const uint32_t *src = t.pixels + (size_t) sy * (size_t) w;
        uint32_t *dst = t.pixels + (size_t) py * (size_t) w;
        if(dst != src) std::memcpy(dst, src, (size_t) w * sizeof(uint32_t));
        for(int px = 0; px < w; px += s)
        {
            const uint32_t c = dst[px];
            const int e = px + s < w ? px + s : w;
            for(int k = px + 1; k < e; ++k) dst[k] = c;
        }
    }
}

static ZVao &vao()
{
    return g_ctx.vaos[g_ctx.current_vao];
}

static ZProgram *program()
{
    auto it = g_ctx.programs.find(g_ctx.current_program);
    return it == g_ctx.programs.end() ? nullptr : &it->second;
}

static GLuint gen_id()
{
    ensure_init();
    return g_ctx.next_id++;
}

static void set_error(GLenum error)
{
    if(g_ctx.last_error == GL_NO_ERROR) g_ctx.last_error = error;
}

static bool valid_shader_type(GLenum type)
{
    switch(type)
    {
    case GL_VERTEX_SHADER:
    case GL_FRAGMENT_SHADER:
    case GL_COMPUTE_SHADER:
    case GL_GEOMETRY_SHADER:
    case GL_TESS_CONTROL_SHADER:
    case GL_TESS_EVALUATION_SHADER:
        return true;
    default:
        return false;
    }
}

static bool shader_source_valid(const ZShader &shader)
{
    if(!shader.compiled && shader.source.empty()) return false;
    if(shader.source.find("void") == std::string::npos) return false;
    if(shader.source.find("main") == std::string::npos) return false;
    return true;
}

/* 鏉╂垳鎶€ fragment shader閿涙俺鐦戦崚顐ゎ儑娑撯偓娑擃亜鐖堕柌?vec4(r,g,b,a)閿涘瞼鏁ゆ禍搴℃祼鐎规岸顤侀懝鑼剁翻閸戞亽鈧?*/
static bool fragment_constant_color(const ZShader &shader, float out[4])
{
    size_t pos = shader.source.find("vec4(");
    if(pos == std::string::npos) return false;
    const char *p = shader.source.c_str() + pos + 5;
    while(*p == ' ' || *p == '\t') ++p;
    if(!(*p == '-' || *p == '+' || *p == '.' || std::isdigit((unsigned char) *p))) return false;
    for(int i = 0; i < 4; ++i)
    {
        char *end = nullptr;
        out[i] = std::strtof(p, &end);
        if(end == p) return false;
        p = end;
        while(*p == ' ' || *p == '\t') ++p;
        if(i < 3)
        {
            if(*p != ',') return false;
            ++p;
            while(*p == ' ' || *p == '\t') ++p;
        }
    }
    return true;
}

static GLenum attrib_type_from_token(const std::string &token)
{
    if(token == "vec2") return GL_FLOAT_VEC2;
    if(token == "vec3") return GL_FLOAT_VEC3;
    if(token == "vec4") return GL_FLOAT_VEC4;
    if(token == "mat2") return GL_FLOAT_MAT2;
    if(token == "mat3") return GL_FLOAT_MAT3;
    if(token == "mat4") return GL_FLOAT_MAT4;
    if(token == "float") return GL_FLOAT;
    if(token == "int") return GL_INT;
    if(token == "ivec2") return GL_INT_VEC2;
    if(token == "ivec3") return GL_INT_VEC3;
    if(token == "ivec4") return GL_INT_VEC4;
    if(token == "uint") return GL_UNSIGNED_INT;
    if(token == "uvec2") return GL_UNSIGNED_INT_VEC2;
    if(token == "uvec3") return GL_UNSIGNED_INT_VEC3;
    if(token == "uvec4") return GL_UNSIGNED_INT_VEC4;
    if(token == "bool") return GL_BOOL;
    return 0;
}

static GLenum uniform_type_from_token(const std::string &token)
{
    if(token == "float") return GL_FLOAT;
    if(token == "vec2") return GL_FLOAT_VEC2;
    if(token == "vec3") return GL_FLOAT_VEC3;
    if(token == "vec4") return GL_FLOAT_VEC4;
    if(token == "int") return GL_INT;
    if(token == "ivec2") return GL_INT_VEC2;
    if(token == "ivec3") return GL_INT_VEC3;
    if(token == "ivec4") return GL_INT_VEC4;
    if(token == "uint") return GL_UNSIGNED_INT;
    if(token == "uvec2") return GL_UNSIGNED_INT_VEC2;
    if(token == "uvec3") return GL_UNSIGNED_INT_VEC3;
    if(token == "uvec4") return GL_UNSIGNED_INT_VEC4;
    if(token == "bool") return GL_BOOL;
    if(token == "mat2") return GL_FLOAT_MAT2;
    if(token == "mat3") return GL_FLOAT_MAT3;
    if(token == "mat4") return GL_FLOAT_MAT4;
    if(token == "sampler2D" || token == "isampler2D" || token == "usampler2D") return GL_SAMPLER_2D;
    if(token == "sampler3D") return GL_SAMPLER_3D;
    if(token == "samplerCube") return GL_SAMPLER_CUBE;
    if(token == "sampler2DArray") return GL_SAMPLER_2D_ARRAY;
    if(token == "samplerBuffer") return GL_SAMPLER_2D;
    return 0;
}

/* 閺嬩胶鐣?uniform 閸欏秴鐨犻敍姘瘻鐞涘矁鐦戦崚?"uniform <type> <name>[N];"閿涘苯鍨庨柊宥夆偓鎺戭杻 location閵?*/
static int es3_uniform_comps(GLenum t)
{
    switch(t)
    {
        case GL_FLOAT: case GL_INT: case GL_BOOL: return 1;
        case GL_SAMPLER_2D: case GL_SAMPLER_CUBE: return 1;
        case GL_FLOAT_VEC2: return 2;
        case GL_FLOAT_VEC3: return 3;
        case GL_FLOAT_VEC4: return 4;
        case GL_FLOAT_MAT2: return 4;
        case GL_FLOAT_MAT3: return 9;
        case GL_FLOAT_MAT4: return 16;
    }
    return 1;
}

static std::vector<ZUniform> parse_uniforms(const ZProgram &program)
{
    std::vector<ZUniform> out;
    for(GLuint shader_id : program.shaders)
    {
        auto sit = g_ctx.shaders.find(shader_id);
        if(sit == g_ctx.shaders.end()) continue;
        const std::string &source = sit->second.source;
        size_t pos = 0;
        while((pos = source.find("uniform ", pos)) != std::string::npos)
        {
            if(pos > 0 && (std::isalnum((unsigned char) source[pos - 1]) || source[pos - 1] == '_'))
            { pos += 8; continue; }
            size_t start = pos + 8;
            size_t semi = source.find(';', start);
            if(semi == std::string::npos) break;
            std::string decl = source.substr(start, semi - start);
            pos = semi + 1;
            std::istringstream words(decl);
            std::string type_token, name_token;
            while(words >> type_token)
            {
                if(type_token == "highp" || type_token == "mediump" ||
                   type_token == "lowp" || type_token == "const") continue;
                break;
            }
            if(type_token.empty() || !(words >> name_token)) continue;
            GLenum type = uniform_type_from_token(type_token);
            if(!type) continue;
            int size = 1;
            size_t bracket = name_token.find('[');
            if(bracket != std::string::npos)
            {
                size = std::max(1, std::atoi(name_token.c_str() + bracket + 1));
                name_token.resize(bracket);
            }
            bool duplicate = false;
            for(const auto &u : out) if(u.name == name_token) { duplicate = true; break; }
            if(duplicate) continue;
            ZUniform u;
            u.name = name_token;
            u.type = type;
            u.size = size;
            u.comps = es3_uniform_comps(type);
            u.elems.assign((size_t) size * (size_t) u.comps, 0.0f);
            u.location = (GLint) out.size();
            out.push_back(u);
        }
    }
    return out;
}

/* 閺嬩胶鐣濇い鍓佸仯鐏炵偞鈧冨冀鐏忓嫸绱伴崣顏囩槕閸?"in <type> <name>" / "attribute <type> <name>"閿? * 娴犮儱寮烽崣顖炩偓澶屾畱 layout(location=N)閵嗗倷绗夋潻鑺ョ湴鐎瑰本鏆?GLSL 鐟欙絾鐎介敍灞筋檮鏉╂垳鎶€鐎圭偟骞囨担璺ㄦ暏閵?*/
/* 返回缓存里的引用：以前每个 draw 都要把 vector（含每个属性的 std::string）复制一遍，
 * 615 个 draw × 5 次查属性 = 每帧几千次堆分配。 */
static const std::vector<ZActiveAttrib> &active_attribs(const ZProgram &program)
{
    if(program.attribs_cached) return program.attribs;
    std::vector<ZActiveAttrib> out;
    GLint next_location = 0;
    for(GLuint shader_id : program.shaders)
    {
        auto sit = g_ctx.shaders.find(shader_id);
        if(sit == g_ctx.shaders.end() || sit->second.type != GL_VERTEX_SHADER) continue;
        std::string source = sit->second.source;
        size_t pos = 0;
        while(pos < source.size())
        {
            size_t eol = source.find('\n', pos);
            if(eol == std::string::npos) eol = source.size();
            std::string line = source.substr(pos, eol - pos);
            pos = (eol < source.size()) ? eol + 1 : source.size();

            if(line.find("//") == 0) continue;
            /* 涓€琛岄噷鍙兘鍐欏涓?attribute锛堢ず渚嬮〉闈㈠父鎶婃暣涓?shader 鍘嬫垚涓€琛岋級銆?
             * 鍘熸潵姣忚鍙绗竴涓紝鍚庨潰鐨?aUV 灏辨嬁涓嶅埌 location锛実etAttribLocation
             * 杩斿洖 -1锛岄〉闈㈠啀 vertexAttribPointer(-1,鈥?16,8) 灏辨妸浣嶇疆灞炴€х殑缁戝畾
             * 椤舵帀 鈥斺€?椤剁偣璇诲埌鐨勬槸 uv 鍒嗛噺锛屽嚑浣曟暣浣撶缉鍒板睆骞曚腑蹇冦€?*/
            size_t c = 0;
            while(c < line.size())
            {
            size_t in_pos = line.find("in ", c);
            size_t attr_pos = line.find("attribute ", c);
            size_t token_pos = std::string::npos;
            size_t token_len = 0;
            if(attr_pos != std::string::npos && (in_pos == std::string::npos || attr_pos <= in_pos)) { token_pos = attr_pos; token_len = 10; }
            else if(in_pos != std::string::npos) { token_pos = in_pos; token_len = 3; }
            if(token_pos == std::string::npos) break;
            if(token_pos > 0 && line[token_pos - 1] != ' ' && line[token_pos - 1] != '\t') { c = token_pos + 1; continue; }

            size_t i = token_pos + token_len;
            while(i < line.size() && std::isspace((unsigned char) line[i])) ++i;
            size_t type_begin = i;
            while(i < line.size() && !std::isspace((unsigned char) line[i])) ++i;
            std::string type_token = line.substr(type_begin, i - type_begin);
            /* 璺宠繃绮惧害/鎻掑€肩瓑闄愬畾绗︼細attribute mediump vec2 position */
            while(type_token == "lowp" || type_token == "mediump" || type_token == "highp" ||
                  type_token == "flat" || type_token == "smooth" || type_token == "noperspective")
            {
                while(i < line.size() && std::isspace((unsigned char) line[i])) ++i;
                type_begin = i;
                while(i < line.size() && !std::isspace((unsigned char) line[i])) ++i;
                type_token = line.substr(type_begin, i - type_begin);
            }
            while(i < line.size() && std::isspace((unsigned char) line[i])) ++i;
            size_t name_begin = i;
            while(i < line.size() && (std::isalnum((unsigned char) line[i]) || line[i] == '_')) ++i;
            std::string name = line.substr(name_begin, i - name_begin);
            if(i > c) c = i; else c = c + 1;
            if(name.empty()) continue;

            GLenum type = attrib_type_from_token(type_token);
            if(!type) continue;

            GLint location = next_location;
            size_t loc = line.find("location");
            if(loc != std::string::npos)
            {
                size_t eq = line.find('=', loc);
                if(eq != std::string::npos)
                {
                    size_t j = eq + 1;
                    while(j < line.size() && std::isspace((unsigned char) line[j])) ++j;
                    int value = 0;
                    while(j < line.size() && std::isdigit((unsigned char) line[j]))
                    {
                        value = value * 10 + (line[j] - '0');
                        ++j;
                    }
                    location = value;
                }
            }
            out.push_back({name, 1, type, location});
            if(location >= next_location) next_location = location + 1;
            }
        }
    }
    program.attribs = out;
    program.attribs_cached = true;
    return program.attribs;
}

static bool attrib_enabled(GLuint index)
{
    auto vit = vao().attribs.find(index);
    return vit != vao().attribs.end() && (vit->second.enabled || vit->second.buffer != 0);
}

/* 实例化绘制：three.js / ROYGBIV 的 InstancedBufferGeometry 把"第几个实例在哪、朝哪"
 * 放在 divisor=1 的属性里（positionOffset / quaternion / color / alpha）。引擎过去只把同一份
 * 几何原样画 N 遍，所有实例叠在一个点上 —— electroShock 那栋楼因此一片空白。
 * 下面这组状态由 glDraw*Instanced 的实例循环设置，read_attrib 读 position 时按实例旋转+平移。 */
static int    g_inst_current = 0;          /* 当前实例号 */
static bool   g_inst_xform_on = false;     /* 本 draw 需要按实例变换 position */
static GLuint g_inst_pos_attr = 0xFFFFFFFFu;
static float  g_inst_off[3] = {0, 0, 0};
static float  g_inst_quat[4] = {0, 0, 0, 1};
static float  g_inst_tint[4] = {1, 1, 1, 1};

/* 采样器对象（ES3）：绑定到纹理单元后，把它的过滤/环绕参数套用到该单元上的贴图。
 * 状态与实现都放在这里（C++ 侧内部静态函数），供 glBindTexture / glBindSampler 调用。
 * 不能只在 gl* 区里定义——那一整段在 extern "C" 里，同名 C++ 声明会撞成歧义。 */
struct Es3Sampler
{
    GLint min_filter = GL_LINEAR;
    GLint mag_filter = GL_LINEAR;
    GLint wrap_s     = GL_REPEAT;
    GLint wrap_t     = GL_REPEAT;
};
static std::unordered_map<GLuint, Es3Sampler> g_samplers;
static GLuint g_sampler_unit[8] = {0, 0, 0, 0, 0, 0, 0, 0};
static GLuint g_next_sampler = 1;

/* 快照式套用：采样仍然读"贴图自带的 filter/wrap 字段"。先 bindSampler 后 bindTexture、
 * 或反过来，两种顺序都能拿到正确参数；不绑 sampler 时贴图参数照旧（等价默认 sampler）。 */
static void es3_apply_sampler(GLuint unit)
{
    if(unit >= 8u) return;
    GLuint sid = g_sampler_unit[unit];
    if(!sid) return;
    auto sit = g_samplers.find(sid);
    if(sit == g_samplers.end()) return;
    auto tit = g_ctx.textures.find(g_ctx.bound_texture[unit]);
    if(tit == g_ctx.textures.end()) return;
    tit->second.min_filter = sit->second.min_filter;
    tit->second.mag_filter = sit->second.mag_filter;
    tit->second.wrap_s = sit->second.wrap_s;
    tit->second.wrap_t = sit->second.wrap_t;
}

struct ZAttrFast
{
    GLuint index;
    const unsigned char *base;
    size_t stride;
    size_t comps;
    size_t comp_size;
    size_t poff;
    size_t nbytes;
    int    type;
    GLuint divisor;
    const float *cval;
};
static std::vector<ZAttrFast> g_afast;
static unsigned g_attr_epoch = 0;
static unsigned g_afast_epoch = 0xFFFFFFFFu;
static GLuint   g_afast_vao = 0xFFFFFFFFu;

static void attrib_warm()
{
    g_afast.clear();
    g_afast_epoch = g_attr_epoch;
    g_afast_vao = g_ctx.current_vao;
    const ZVao &v = vao();
    g_afast.reserve(v.attribs.size());
    for(std::map<GLuint, ZAttrib>::const_iterator it = v.attribs.begin(); it != v.attribs.end(); ++it)
    {
        const ZAttrib &a = it->second;
        ZAttrFast f;
        f.index = it->first;
        f.base = nullptr;
        f.comps = (size_t) std::max(1, (int) a.size);
        f.comp_size = (a.type == GL_FLOAT || a.type == GL_INT || a.type == GL_UNSIGNED_INT) ? 4
                    : (a.type == GL_SHORT || a.type == GL_UNSIGNED_SHORT || a.type == GL_HALF_FLOAT) ? 2 : 1;
        f.stride = a.stride ? (size_t) a.stride : f.comps * f.comp_size;
        f.poff = (size_t) (uintptr_t) a.pointer;
        f.nbytes = 0;
        f.type = (int) a.type;
        f.divisor = a.divisor;
        f.cval = nullptr;
        if(!a.enabled && a.buffer == 0)
        {
            f.cval = a.cval;
            g_afast.push_back(f);
            continue;
        }
        auto bit = g_ctx.buffers.find(a.buffer);
        if(bit == g_ctx.buffers.end()) continue;
        f.base = bit->second.data.empty() ? nullptr : bit->second.data.data();
        f.nbytes = bit->second.data.size();
        if(!f.base) continue;
        g_afast.push_back(f);
    }
}
static void read_attrib(GLuint index, int vertex, float out[4])
{
    out[0] = 0.0f;
    out[1] = 0.0f;
    out[2] = 0.0f;
    out[3] = 1.0f;
    if(g_afast_epoch != g_attr_epoch || g_afast_vao != g_ctx.current_vao) attrib_warm();
    bool attr_done = false;
    for(size_t k = 0; k < g_afast.size(); ++k)
    {
        const ZAttrFast &f = g_afast[k];
        if(f.index != index) continue;
        if(f.cval)
        {
            out[0] = f.cval[0]; out[1] = f.cval[1]; out[2] = f.cval[2]; out[3] = f.cval[3];
            attr_done = true;
            break;
        }
        int vtx = (f.divisor > 0) ? (g_inst_current / (int) f.divisor) : vertex;
        size_t off = f.poff + f.stride * (size_t) vtx;
        if(off + f.comps * f.comp_size > f.nbytes) { attr_done = true; break; }
        const unsigned char *p = f.base + off;
        for(size_t i = 0; i < 4; ++i)
        {
            float v = (i == 3) ? 1.0f : 0.0f;
            if(i >= f.comps) { out[i] = v; continue; }
            if(f.type == GL_FLOAT) std::memcpy(&v, p + i * 4, 4);
            else if(f.type == GL_BYTE) v = (float) ((const signed char *) p)[i];
            else if(f.type == GL_UNSIGNED_BYTE) v = (float) p[i];
            else if(f.type == GL_SHORT) v = (float) ((const short *) p)[i];
            else if(f.type == GL_UNSIGNED_SHORT) v = (float) ((const unsigned short *) p)[i];
            else if(f.type == GL_INT) v = (float) ((const int *) p)[i];
            else if(f.type == GL_UNSIGNED_INT) v = (float) ((const unsigned int *) p)[i];
            out[i] = v;
        }
        attr_done = true;
        break;
    }
    if(attr_done) { }
    else
    {
    auto vit = vao().attribs.find(index);
    if(vit == vao().attribs.end()) return;
    /* 数组关闭（enabled=false 且没有 VBO 来源）：走常量顶点属性，这是 ES3 的
     * glVertexAttrib4f 语义。以前这里一律返回 (0,0,0,1)，于是所有"关掉数组改用
     * 常量"的写法（顶点色、单位法线、屏幕坐标这类）全部被抹成零。 */
    if(!vit->second.enabled && vit->second.buffer == 0)
    {
        out[0] = vit->second.cval[0];
        out[1] = vit->second.cval[1];
        out[2] = vit->second.cval[2];
        out[3] = vit->second.cval[3];
        return;
    }
    const ZAttrib &a = vit->second;
    auto bit = g_ctx.buffers.find(a.buffer);
    if(bit == g_ctx.buffers.end()) return;
    /* divisor>0：这个属性的下标不是顶点号而是实例号（WebGL 规范 index = instanceID / divisor）。 */
    int vtx = vertex;
    if(a.divisor > 0) vtx = g_inst_current / (int) a.divisor;
    size_t comps = (size_t) std::max(1, (int) a.size);
    size_t comp_size = (a.type == GL_FLOAT || a.type == GL_INT || a.type == GL_UNSIGNED_INT) ? 4
                     : (a.type == GL_SHORT || a.type == GL_UNSIGNED_SHORT || a.type == GL_HALF_FLOAT) ? 2 : 1;
    size_t stride = a.stride ? (size_t) a.stride : comps * comp_size;
    size_t offset = (size_t) (uintptr_t) a.pointer + stride * (size_t) vtx;
    if(offset + comps * comp_size > bit->second.data.size()) return;
    const unsigned char *p = bit->second.data.data() + offset;
    for(size_t i = 0; i < 4; ++i)
    {
        float v = (i == 3) ? 1.0f : 0.0f;
        if(i >= comps)
        {
            out[i] = v;
            continue;
        }
        if(a.type == GL_FLOAT) std::memcpy(&v, p + i * 4, 4);
        else if(a.type == GL_BYTE) v = (float) ((const signed char *) p)[i];
        else if(a.type == GL_UNSIGNED_BYTE) v = (float) p[i];
        else if(a.type == GL_SHORT) v = (float) ((const short *) p)[i];
        else if(a.type == GL_UNSIGNED_SHORT) v = (float) ((const unsigned short *) p)[i];
        else if(a.type == GL_INT) v = (float) ((const int *) p)[i];
        else if(a.type == GL_UNSIGNED_INT) v = (float) ((const unsigned int *) p)[i];
        out[i] = v;
    }

    /* 实例化：把实例的 positionOffset / quaternion 折进顶点位置（见上面 g_inst_* 的说明）。
     * 只作用于 position 属性本尊；读 positionOffset / quaternion 自身时 g_inst_xform_on 是关的。 */
    }
    if(g_inst_xform_on && index == g_inst_pos_attr)
    {
        float x = out[0], y = out[1], z = out[2];
        float qx = g_inst_quat[0], qy = g_inst_quat[1], qz = g_inst_quat[2], qw = g_inst_quat[3];
        float len2 = qx * qx + qy * qy + qz * qz + qw * qw;
        if(len2 > 1e-12f)
        {
            /* v' = v + 2*q.vec*(q.vec×v) + 2*q.w*(q.vec×v)… 标准四元数旋转式 */
            float tx = 2.0f * (qy * z - qz * y);
            float ty = 2.0f * (qz * x - qx * z);
            float tz = 2.0f * (qx * y - qy * x);
            x = x + qw * tx + (qy * tz - qz * ty);
            y = y + qw * ty + (qz * tx - qx * tz);
            z = z + qw * tz + (qx * ty - qy * tx);
        }
        out[0] = x + g_inst_off[0];
        out[1] = y + g_inst_off[1];
        out[2] = z + g_inst_off[2];
    }
}

static unsigned char tex_channel(const ZTexture &t, int x, int y, int c)
{
    if(t.data.empty() || t.width <= 0 || t.height <= 0) return 0;
    if(t.wrap_s == GL_REPEAT) x = ((x % t.width) + t.width) % t.width;
    if(t.wrap_t == GL_REPEAT) y = ((y % t.height) + t.height) % t.height;
    x = std::max(0, std::min(t.width - 1, x));
    y = std::max(0, std::min(t.height - 1, y));
    size_t at = ((size_t) y * (size_t) t.width + (size_t) x) * 4 + (size_t) c;
    return at < t.data.size() ? t.data[at] : 0;
}

/* 涓€娆″畾浣嶄竴涓?texel 鐨?RGBA 棣栧瓧鑺傦細wrap 涓庨挸鍒跺彧鍋氫竴閬嶃€?
 * tex_channel 鏄寜"鍗曚釜閫氶亾"鍙栫殑锛屽弻绾挎€ц鍙?4 涓?texel 鐨?4 涓€氶亾锛?
 * 绛変簬鎶婂悓鏍风殑鍙栨ā/閽冲埗/瓒婄晫鍒ゆ柇閲嶅鍋氫簡 16 娆?鈥斺€?杩欐槸閫愬儚绱犵儹璺緞閲?
 * 闄?getenv 涔嬪鏈€澶х殑涓€绗旀氮璐广€?*/
static inline const unsigned char *texel_ptr(const ZTexture &t, int x, int y)
{
    if(t.data.empty() || t.width <= 0 || t.height <= 0) return nullptr;
    if(t.wrap_s == GL_REPEAT) { x %= t.width; if(x < 0) x += t.width; }
    if(t.wrap_t == GL_REPEAT) { y %= t.height; if(y < 0) y += t.height; }
    if(x < 0) x = 0; else if(x >= t.width) x = t.width - 1;
    if(y < 0) y = 0; else if(y >= t.height) y = t.height - 1;
    size_t at = ((size_t) y * (size_t) t.width + (size_t) x) * 4;
    if(at + 3 >= t.data.size()) return nullptr;
    return t.data.data() + at;
}

static inline const unsigned char *texel_ptr_lv(const ZTexture &t, const unsigned char *d,
                                                int w, int h, int x, int y)
{
    if(!d || w <= 0 || h <= 0) return nullptr;
    if(t.wrap_s == GL_REPEAT) { x %= w; if(x < 0) x += w; }
    if(t.wrap_t == GL_REPEAT) { y %= h; if(y < 0) y += h; }
    if(x < 0) x = 0; if(x >= w) x = w - 1;
    if(y < 0) y = 0; if(y >= h) y = h - 1;
    return d + ((size_t) y * (size_t) w + (size_t) x) * 4;
}

/* Bilinear sample inside one mip level. */
static void sample_level_bilinear(const ZTexture &t, const unsigned char *d, int w, int h,
                                  float u, float v, unsigned char out[4])
{
    static const unsigned char kZero[4] = {0, 0, 0, 0};
    float fu = u, fv = v;
    if(t.wrap_s == GL_REPEAT) fu -= std::floor(fu);
    if(t.wrap_t == GL_REPEAT) fv -= std::floor(fv);
    fu = std::max(0.0f, std::min(1.0f, fu));
    fv = std::max(0.0f, std::min(1.0f, fv));
    float fx = fu * (float) w - 0.5f;
    float fy = fv * (float) h - 0.5f;
    int x0 = (int) std::floor(fx), y0 = (int) std::floor(fy);
    float tx = fx - (float) x0, ty = fy - (float) y0;
    const unsigned char *p00 = texel_ptr_lv(t, d, w, h, x0, y0);
    const unsigned char *p10 = texel_ptr_lv(t, d, w, h, x0 + 1, y0);
    const unsigned char *p01 = texel_ptr_lv(t, d, w, h, x0, y0 + 1);
    const unsigned char *p11 = texel_ptr_lv(t, d, w, h, x0 + 1, y0 + 1);
    if(!p00) p00 = kZero; if(!p10) p10 = kZero;
    if(!p01) p01 = kZero; if(!p11) p11 = kZero;
    const float sx = 1.0f - tx, sy = 1.0f - ty;
    for(int c = 0; c < 4; ++c)
    {
        const float top = (float) p00[c] * sx + (float) p10[c] * tx;
        const float bot = (float) p01[c] * sx + (float) p11[c] * tx;
        const float val = top * sy + bot * ty;
        out[c] = (unsigned char) std::max(0.0f, std::min(255.0f, val));
    }
}

static void sample_texture(const ZTexture &t, float u, float v, unsigned char out[4])
{
    static const unsigned char kZero[4] = {0, 0, 0, 0};
    if(t.data.empty() || t.width <= 0 || t.height <= 0)
    {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    float fu = u, fv = v;
    if(t.wrap_s == GL_REPEAT) fu -= std::floor(fu);
    if(t.wrap_t == GL_REPEAT) fv -= std::floor(fv);
    fu = std::max(0.0f, std::min(1.0f, fu));
    fv = std::max(0.0f, std::min(1.0f, fv));
    if(t.mag_filter == GL_NEAREST)
    {
        int x = (int) (fu * (float) t.width);
        int y = (int) (fv * (float) t.height);
        if(x >= t.width) x = t.width - 1;
        if(y >= t.height) y = t.height - 1;
        const unsigned char *p = texel_ptr(t, x, y);
        if(!p) p = kZero;
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
        return;
    }
    float fx = fu * (float) t.width - 0.5f;
    float fy = fv * (float) t.height - 0.5f;
    int x0 = (int) std::floor(fx), y0 = (int) std::floor(fy);
    float tx = fx - (float) x0, ty = fy - (float) y0;
    const unsigned char *p00 = texel_ptr(t, x0, y0);
    const unsigned char *p10 = texel_ptr(t, x0 + 1, y0);
    const unsigned char *p01 = texel_ptr(t, x0, y0 + 1);
    const unsigned char *p11 = texel_ptr(t, x0 + 1, y0 + 1);
    if(!p00) p00 = kZero;
    if(!p10) p10 = kZero;
    if(!p01) p01 = kZero;
    if(!p11) p11 = kZero;
    float sx = 1.0f - tx, sy = 1.0f - ty;
    /* 这个探针原来在函数体里直接 getenv：每个像素 × 每次采样都查一遍环境块，
     * 全屏 9-tap 模糊一趟就是上百万次 getenv（electricflower 的 bloom pass 单趟
     * 3.7 秒，就是这个开销）。改成静态缓存一次。 */
    static const bool s_dbg_samptex = std::getenv("ZCAT_DEBUG_SAMPLETEX") != nullptr;
    if(s_dbg_samptex && g_ctx.current_program == 37 && t.width > 100)
    {
        static int s_st = 0;
        if(s_st < 10)
        {
            ++s_st;
            std::fprintf(stderr,
                "[samptex] %d %dx%d u=%.3f v=%.3f -> x=%d y=%d p00=%d,%d,%d p10=%d,%d,%d\n",
                s_st, t.width, t.height, fu, fv, x0, y0, p00[0], p00[1], p00[2], p10[0], p10[1],
                p10[2]);
        }
    }
    /* 鍙岀嚎鎬ф敼鍐欐垚涓ゆ姘村钩鎻掑€煎啀绔栫洿娣峰悎锛氭瘡涓€氶亾鍙墿 4 娆′箻鍔狅紝
     * 鑰屼笖 4 涓?texel 鐨勬寚閽堟棭宸茬畻濂斤紝涓嶅啀閲嶅鍙栨ā/閽冲埗銆?*/
    for(int c = 0; c < 4; ++c)
    {
        float top = (float) p00[c] * sx + (float) p10[c] * tx;
        float bot = (float) p01[c] * sx + (float) p11[c] * tx;
        float value = top * sy + bot * ty;
        out[c] = (unsigned char) std::max(0.0f, std::min(255.0f, value));
    }
}

/* Mip-aware sampling: level chosen from lod; falls back to level 0. */
static void sample_texture_lod(const ZTexture &t, float u, float v, float lod, unsigned char out[4])
{
    if(lod < 0.5f || t.mips.empty()) { sample_texture(t, u, v, out); return; }
    int lv = (int) (lod + 0.5f);
    if(lv > (int) t.mips.size()) lv = (int) t.mips.size();
    const ZTexture::ZMip &m = t.mips[(size_t) (lv - 1)];
    sample_level_bilinear(t, m.data.data(), m.w, m.h, u, v, out);
}

/* ---------------- 绔嬫柟浣撹创鍥炬寜鏂瑰悜閲囨牱 ----------------
 * 涔嬪墠 samplerCube 鏄妸灞忓箷鍧愭爣褰?鏌愪竴寮犻潰"鐨?uv锛屽ぉ绌恒€佺幓鐠冨弽灏勩€?
 * 楸肩殑楂樺厜鍏ㄩ兘鎷夸笉鍒扮湡姝ｇ殑鏂瑰悜銆傝繖閲屾寜 GL 瑙勫畾鍋氾細鏂瑰悜 鈫?涓昏酱閫夐潰 鈫?
 * 闈㈠唴 (s,t) 鈫?鍙岀嚎鎬с€?*/
static void cube_face_texel(const std::vector<unsigned char> &d, int w, int h,
                            float s, float tt, unsigned char out[4])
{
    static const unsigned char kZero[4] = {0, 0, 0, 0};
    if(d.empty() || w <= 0 || h <= 0)
    {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    s = std::max(0.0f, std::min(1.0f, s));
    tt = std::max(0.0f, std::min(1.0f, tt));
    float fx = s * (float) w - 0.5f;
    float fy = tt * (float) h - 0.5f;
    int x0 = (int) std::floor(fx), y0 = (int) std::floor(fy);
    float tx = fx - (float) x0, ty = fy - (float) y0;
    /* 鍥涗釜 texel 涓€娆″彇濂斤紝鍐嶅仛涓ゆ姘村钩鎻掑€?+ 涓€娆＄珫鐩存贩鍚堛€?*/
    const unsigned char *p[4];
    int xs[2] = {x0, x0 + 1}, ys[2] = {y0, y0 + 1};
    for(int j = 0; j < 2; ++j)
        for(int i = 0; i < 2; ++i)
        {
            int x = xs[i], y = ys[j];
            if(x < 0) x = 0; else if(x >= w) x = w - 1;
            if(y < 0) y = 0; else if(y >= h) y = h - 1;
            size_t at = ((size_t) y * (size_t) w + (size_t) x) * 4;
            p[j * 2 + i] = (at + 3 < d.size()) ? d.data() + at : kZero;
        }
    float sx = 1.0f - tx, sy = 1.0f - ty;
    for(int c = 0; c < 4; ++c)
    {
        float top = (float) p[0][c] * sx + (float) p[1][c] * tx;
        float bot = (float) p[2][c] * sx + (float) p[3][c] * tx;
        out[c] = (unsigned char) std::max(0.0f, std::min(255.0f, top * sy + bot * ty));
    }
}

static bool sample_cube(const ZTexture &t, const float dir[3], unsigned char out[4])
{
    if(!t.is_cube) return false;
    float dx = dir[0], dy = dir[1], dz = dir[2];
    float ax = std::fabs(dx), ay = std::fabs(dy), az = std::fabs(dz);
    float ma = std::max(ax, std::max(ay, az));
    if(ma < 1e-6f)
    {
        out[0] = out[1] = out[2] = out[3] = 0;
        return true;
    }
    int face;
    float s, tt;
    if(ax >= ay && ax >= az)
    {
        if(dx > 0.0f) { face = 0; s = -dz / ax; tt = -dy / ax; }   /* POSITIVE_X */
        else          { face = 1; s =  dz / ax; tt = -dy / ax; }   /* NEGATIVE_X */
    }
    else if(ay >= az)
    {
        if(dy > 0.0f) { face = 2; s =  dx / ay; tt =  dz / ay; }   /* POSITIVE_Y */
        else          { face = 3; s =  dx / ay; tt = -dz / ay; }   /* NEGATIVE_Y */
    }
    else
    {
        if(dz > 0.0f) { face = 4; s =  dx / az; tt = -dy / az; }   /* POSITIVE_Z */
        else          { face = 5; s = -dx / az; tt = -dy / az; }   /* NEGATIVE_Z */
    }
    float u = 0.5f * (s + 1.0f);
    float v = 0.5f * (1.0f - tt);
    cube_face_texel(t.faces[face], t.face_w[face], t.face_h[face], u, v, out);
    return true;
}

/* find_mat4 瀹氫箟鍦ㄤ笅闈紙閲囨牱閾句箣鍚庯級锛岃繖閲屽厛澹版槑銆?*/
static const float *find_mat4(const ZProgram &p, std::initializer_list<const char *> names);
static bool uniform_vec3(const ZProgram &p, const char *name, float out[3]);
static float uniform_scalar(const ZProgram &p, const char *name, float fallback);
static const float *find_mat2(const ZProgram &p, std::initializer_list<const char *> names);

/* 涓€鍍忕礌鐨勭珛鏂逛綋閲囨牱鏂瑰悜銆?
 * 澶╃┖鐩掓湁涓ょ锛氱畝鍗曠増鎶?NDC 浣嶇疆鍠?viewDirectionProjectionInverse 鍐嶉櫎 w锛?
 * 鎶樺皠鐗堬紙fishtank 鐢ㄧ殑灏辨槸杩欎釜锛夊厛 viewProjectionInverse 鎶?v_position 鍙樺埌
 * 瑙嗗浘绌洪棿銆佸啀鍑忓幓鐩告満浣嶇疆寰楀埌瑙傚療鏂瑰悜銆備袱涓増鏈兘鎸?GLSL 閲岄偅鍑犺绠椼€?*/
static bool cube_direction_pre(const float *msimple, const float *mp, const float *vi,
                               const float vpos[4], float dir[3])
{
    if(msimple)
    {
        float r[4];
        for(int i = 0; i < 4; ++i)
            r[i] = msimple[i] * vpos[0] + msimple[4 + i] * vpos[1] +
                   msimple[8 + i] * vpos[2] + msimple[12 + i] * vpos[3];
        if(std::fabs(r[3]) < 1e-9f) return false;
        float q[3] = {r[0] / r[3], r[1] / r[3], r[2] / r[3]};
        float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        if(len < 1e-9f) return false;
        dir[0] = q[0] / len; dir[1] = q[1] / len; dir[2] = q[2] / len;
        return true;
    }
    if(!mp || !vi) return false;
    float f[4];
    for(int i = 0; i < 4; ++i)
        f[i] = mp[i] * vpos[0] + mp[4 + i] * vpos[1] +
               mp[8 + i] * vpos[2] + mp[12 + i] * vpos[3];
    if(std::fabs(f[3]) < 1e-9f) return false;
    float q[3] = {f[0] / f[3] - vi[12], f[1] / f[3] - vi[13], f[2] / f[3] - vi[14]};
    float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
    if(len < 1e-9f) return false;
    dir[0] = q[0] / len; dir[1] = q[1] / len; dir[2] = q[2] / len;
    return true;
}

static bool cube_direction(const ZProgram &p, const float vpos[4], float dir[3])
{
    return cube_direction_pre(find_mat4(p, {"viewDirectionProjectionInverse",
                                            "u_viewDirectionProjectionInverse"}),
                              find_mat4(p, {"viewProjectionInverse", "u_viewProjectionInverse"}),
                              find_mat4(p, {"viewInverse", "u_viewInverse"}), vpos, dir);
}

/* find a float uniform by name (bare name or with u_ prefix) */
static const ZUniform *find_uniform_f(const ZProgram &p, const char *name)
{
    const std::string bare = name;
    const std::string with_prefix = std::string("u_") + name;
    for(const ZUniform &u : p.uniforms)
    {
        if(u.name == bare || u.name == with_prefix) return &u;
    }
    return nullptr;
}

/* GLSL refract(). Used by fishtank's refracting skybox. */
static void glsl_refract(const float I[3], const float N[3], float eta, float out[3])
{
    float d = I[0] * N[0] + I[1] * N[1] + I[2] * N[2];
    float k = 1.0f - eta * eta * (1.0f - d * d);
    if(k < 0.0f)
    {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    float s = eta * d + std::sqrt(k);
    for(int i = 0; i < 3; ++i) out[i] = eta * I[i] - s * N[i];
}

/* fishtank 的折射天空盒（refractSkybox）：每像素从相机沿视线打进鱼缸圆柱体，
 * 在近壁折射一次、远壁再折射一次，取第二次出射方向采样立方体，最后按穿行距离
 * 混 10% 的 murk 色（0.1, 0.11, 0.1）。不做这一步，整屏就是一张没畸变的照片。 */
static bool refract_sky_sample(const ZTexture &tex, const float *msimple, const float *mp,
                               const float *vi, const float vpos[4],
                               float radius_sq, float ratio, unsigned char out[4])
{
    float dir[3];
    if(!cube_direction_pre(msimple, mp, vi, vpos, dir)) return false;
    const float cam[3] = {vi ? vi[12] : 0.0f, vi ? vi[13] : 0.0f, vi ? vi[14] : 0.0f};
    float a = dir[0] * dir[0] + dir[2] * dir[2];
    if(a < 1e-9f) { sample_cube(tex, dir, out); return true; }
    float b = 2.0f * (cam[0] * dir[0] + cam[2] * dir[2]);
    float c = cam[0] * cam[0] + cam[2] * cam[2] - radius_sq;
    float disc = b * b - 4.0f * a * c;
    if(disc < 0.0f) { sample_cube(tex, dir, out); return true; }
    float sq = std::sqrt(disc);
    float inv2a = 1.0f / (2.0f * a);
    float tn = (-b - sq) * inv2a;
    float near_pos[3];
    for(int i = 0; i < 3; ++i) near_pos[i] = cam[i] + tn * dir[i];
    float n[3] = {near_pos[0], 0.0f, near_pos[2]};
    float nl = std::sqrt(n[0] * n[0] + n[2] * n[2]);
    if(nl < 1e-9f) { sample_cube(tex, dir, out); return true; }
    n[0] /= nl; n[2] /= nl;
    float refr[3];
    glsl_refract(dir, n, 1.0f / ratio, refr);
    a = refr[0] * refr[0] + refr[2] * refr[2];
    if(a < 1e-9f) { sample_cube(tex, refr, out); return true; }
    b = 2.0f * (near_pos[0] * refr[0] + near_pos[2] * refr[2]);
    c = near_pos[0] * near_pos[0] + near_pos[2] * near_pos[2] - radius_sq;
    disc = b * b - 4.0f * a * c;
    if(disc < 0.0f) { sample_cube(tex, refr, out); return true; }
    sq = std::sqrt(disc);
    inv2a = 1.0f / (2.0f * a);
    float tf = (-b + sq) * inv2a;
    float far_pos[3];
    for(int i = 0; i < 3; ++i) far_pos[i] = near_pos[i] + tf * refr[i];
    float fn[3] = {far_pos[0], 0.0f, far_pos[2]};
    float fl = std::sqrt(fn[0] * fn[0] + fn[2] * fn[2]);
    if(fl < 1e-9f) { sample_cube(tex, refr, out); return true; }
    fn[0] = -fn[0] / fl; fn[2] = -fn[2] / fl;
    float final_dir[3];
    glsl_refract(refr, fn, ratio, final_dir);
    unsigned char sky[4];
    sample_cube(tex, final_dir, sky);
    float murk = std::min(1.0f, tf / 100.0f);
    for(int i = 0; i < 3; ++i)
    {
        float murk_c = (i == 1) ? 0.11f : 0.10f;
        float value = (float) sky[i] / 255.0f * (1.0f - murk) + murk_c * murk;
        out[i] = (unsigned char) std::min(255.0f, std::max(0.0f, value * 255.0f));
    }
    out[3] = sky[3];
    return true;
}

/* ---------------- 杩戜技鐗囧厓鐫€鑹插櫒 ----------------
 * 鍘熸潵鏄?浠?shader 婧愮爜閲屾姞绗竴涓?vec4() 瀛楅潰閲忓綋棰滆壊"锛岃繛
 * gl_FragColor = uColor 杩欑閮芥帴涓嶄綇锛岀函鑹茬粯鍒朵細鏁寸墖娑堝け銆?
 * 涓嬮潰杩欎竴姝ユ壙璁?鍗曚竴 gl_FragColor 璧嬪€?+ 鑷冲涓変釜鍥犲瓙鐩镐箻"杩欎竴涓瓙闆嗭紝
 * 鐢ㄧ湡姝ｇ殑 uniform 鍊?/ 绾圭悊閲囨牱 / uv 鎻掑€煎幓绠楋紝瑕嗙洊璐村浘鐩村嚭涓庣函鑹蹭袱绫汇€?*/
static bool fp_is_ident(const std::string &s)
{
    if(s.empty()) return false;
    for(char c : s)
        if(!(std::isalnum((unsigned char) c) || c == '_')) return false;
    return !std::isdigit((unsigned char) s[0]);
}

/* 婧愮爜閲屾湁娌℃湁 "uniform/varying ... <name>" 杩欐牱鐨勫０鏄?*/
static bool fp_declares(const std::string &src, const char *qual, const std::string &name)
{
    const std::string needle = std::string(qual) + " ";
    size_t pos = 0;
    while((pos = src.find(needle, pos)) != std::string::npos)
    {
        size_t start = pos + needle.size();
        size_t semi = src.find(';', start);
        if(semi == std::string::npos) return false;
        std::string decl = src.substr(start, semi - start);
        size_t bracket = decl.find('[');
        if(bracket != std::string::npos) decl.resize(bracket);
        std::istringstream words(decl);
        std::string tok, last;
        while(words >> tok) last = tok;
        if(last == name) return true;
        pos = semi;
    }
    return false;
}

static std::string fp_trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while(a < b && std::isspace((unsigned char) s[a])) ++a;
    while(b > a && std::isspace((unsigned char) s[b - 1])) --b;
    return s.substr(a, b - a);
}

/* 鎸夐《灞?'*' 鍒囧垎锛堣烦杩囨嫭鍙烽噷鐨勪箻鍙凤級锛屾渶澶?max 娈?*/
static int fp_split_mul(const std::string &s, std::vector<std::string> &out, int max)
{
    int depth = 0;
    size_t start = 0;
    out.clear();
    for(size_t i = 0; i < s.size(); ++i)
    {
        char c = s[i];
        if(c == '(' || c == '[') ++depth;
        else if(c == ')' || c == ']') --depth;
        else if(c == '*' && depth == 0)
        {
            if((int) out.size() >= max - 1) return 0;
            out.push_back(fp_trim(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    out.push_back(fp_trim(s.substr(start)));
    return (int) out.size();
}

static void frag_plan_build(ZFragPlan &plan, const std::string &fs, const std::string &vs)
{
    plan.state = 0;
    plan.count = 0;
    if(fs.empty()) return;

    /* 鍙鍗曚竴璧嬪€硷細澶氬垎鏀?shader 涓€鏃﹁绠€鍖栨垚"绗竴涓垎鏀?灏变細璧板亸銆?*/
    int assigns = 0;
    size_t pos = 0;
    while((pos = fs.find("gl_FragColor", pos)) != std::string::npos) { ++assigns; pos += 12; }
    if(assigns != 1) return;

    size_t p0 = fs.find("gl_FragColor");
    size_t eq = fs.find('=', p0);
    if(eq == std::string::npos) return;
    size_t semi = fs.find(';', eq);
    if(semi == std::string::npos) return;
    std::string rhs = fp_trim(fs.substr(eq + 1, semi - eq - 1));
    if(rhs.empty()) return;

    std::vector<std::string> segs;
    int n = fp_split_mul(rhs, segs, 3);
    if(n <= 0 || n > 3) return;

    for(int i = 0; i < n; ++i)
    {
        ZFragFactor &f = plan.f[i];
        f = ZFragFactor();
        std::string seg = segs[(size_t) i];
        if(seg.compare(0, 10, "texture2D(") == 0)
        {
            /* texture2D(sampler, coord) 鍚庨潰鍙兘璺?.rgb / .rgba */
            size_t close = seg.rfind(')');
            if(close == std::string::npos) return;
            std::string args = seg.substr(10, close - 10);
            size_t comma = args.find(',');
            if(comma == std::string::npos) return;
            std::string sampler = fp_trim(args.substr(0, comma));
            std::string coord   = fp_trim(args.substr(comma + 1));
            if(!fp_is_ident(sampler) || !fp_is_ident(coord)) return;
            if(!fp_declares(fs, "uniform", sampler)) return;
            f.kind = 3;
            f.sampler = sampler;
            f.coord = coord;
        }
        else if(fp_is_ident(seg))
        {
            if(fp_declares(fs, "uniform", seg)) f.kind = 1;
            else if(fp_declares(fs, "varying", seg) || fp_declares(vs, "varying", seg)) f.kind = 2;
            else return;
            f.name = seg;
        }
        else
            return;
    }
    plan.count = n;
    plan.state = 1;
}

/* plan 里的 uniform 名字只解析一次。原来 frag_plan_eval 是每片元对每个因子做
 * 一趟 p.uniforms 的线性字符串比较——软光栅里最贵的一处非数学开销（1024×768
 * 的画布上等于每帧几千万次 std::string 逐字符比较）。glUniform 只改值、不改
 * 表内顺序，所以 p.uniforms 的下标在程序生命周期内稳定，直接缓存成下标即可。 */
static void frag_plan_bind(const ZProgram &p)
{
    ZFragPlan &plan = p.frag;
    for(int i = 0; i < plan.count; ++i)
    {
        ZFragFactor &f = plan.f[i];
        f.uidx = -1;
        if(f.kind != 1 || f.name.empty()) continue;
        for(size_t k = 0; k < p.uniforms.size(); ++k)
            if(p.uniforms[k].name == f.name) { f.uidx = (int) k; break; }
    }
}

static bool frag_plan_ok(const ZProgram &p)
{
    if(p.frag.state < 0)
    {
        std::string fs, vs;
        for(GLuint id : p.shaders)
        {
            auto it = g_ctx.shaders.find(id);
            if(it == g_ctx.shaders.end()) continue;
            if(it->second.type == GL_FRAGMENT_SHADER) fs += it->second.source;
            else if(it->second.type == GL_VERTEX_SHADER) vs += it->second.source;
        }
        frag_plan_build(p.frag, fs, vs);
        frag_plan_bind(p);
        if(std::getenv("ZCAT_DEBUG_FRAG"))
            std::fprintf(stderr, "[frag-plan] prog=%u state=%d count=%d fs=%zu vs=%zu\n",
                         g_ctx.current_program, p.frag.state, p.frag.count, fs.size(), vs.size());
    }
    return p.frag.state == 1;
}

/* 姹傚€硷細varying 鍙 uv 涓€绉嶆彃鍊硷紙draw_textured 鎵嬩笂鍙湁杩欎竴缁勶級 */
static void frag_plan_eval(const ZProgram &p, float u, float v, const ZTexture &tex, float out[4])
{
    out[0] = out[1] = out[2] = out[3] = 1.0f;
    const ZFragPlan &plan = p.frag;
    for(int i = 0; i < plan.count; ++i)
    {
        const ZFragFactor &f = plan.f[i];
        float v4[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        if(f.kind == 1)
        {
            /* 名字在建计划时已解析成下标；找不到就是"名字对不上"，照旧不乘。 */
            if(f.uidx < 0 || (size_t) f.uidx >= p.uniforms.size()) continue;
            const ZUniform &uu = p.uniforms[(size_t) f.uidx];
            if(uu.type == GL_FLOAT) { v4[0] = v4[1] = v4[2] = uu.f[0]; v4[3] = 1.0f; }
            else if(uu.type == GL_FLOAT_VEC2) { v4[0] = uu.f[0]; v4[1] = uu.f[1]; v4[2] = 0.0f; v4[3] = 1.0f; }
            else if(uu.type == GL_FLOAT_VEC3) { v4[0] = uu.f[0]; v4[1] = uu.f[1]; v4[2] = uu.f[2]; v4[3] = 1.0f; }
            else if(uu.type == GL_FLOAT_VEC4) { v4[0] = uu.f[0]; v4[1] = uu.f[1]; v4[2] = uu.f[2]; v4[3] = uu.f[3]; }
        }
        else if(f.kind == 2)
        {
            v4[0] = u; v4[1] = v; v4[2] = 0.0f; v4[3] = 1.0f;
        }
        else if(f.kind == 3)
        {
            unsigned char s[4] = {255, 255, 255, 255};
            sample_texture(tex, u, v, s);
            v4[0] = (float) s[0] / 255.0f;
            v4[1] = (float) s[1] / 255.0f;
            v4[2] = (float) s[2] / 255.0f;
            v4[3] = (float) s[3] / 255.0f;
        }
        for(int k = 0; k < 4; ++k) out[k] *= v4[k];
    }
}


/* ZCAT_FLAT 鐢細鎶婇鑹插帇鍒板浐瀹氱殑 Zdog 寮忔湁闄?palette锛屾ā鎷熷钩娑?
 * shape锛涙瘡涓笁瑙掑舰鍙彇涓€涓唬琛ㄨ壊锛屼笉鍐嶅仛閫愬儚绱犵汗鐞嗘彃鍊笺€?*/
static unsigned char flat_channel(float v)
{
    v = v * 1.08f + 7.0f;
    v = std::max(0.0f, std::min(255.0f, v));
    int q = ((int) (v / 40.0f)) * 40 + 20;
    return (unsigned char) std::max(0, std::min(255, q));
}

static void flat_rgb(float r, float g, float b, unsigned char out[3])
{
    static const unsigned char palette[][3] = {
        { 8, 24, 28},   {16, 54, 58},   {25, 92, 92},   {39,135,128},
        {93,180,168},   {196,171,128},  {226, 92, 73},  {238,190, 92},
        {120,145,145},  {210,230,225}
    };
    r = std::max(0.0f, std::min(255.0f, r * 1.10f + 6.0f));
    g = std::max(0.0f, std::min(255.0f, g * 1.10f + 6.0f));
    b = std::max(0.0f, std::min(255.0f, b * 1.10f + 6.0f));
    float best = 1e30f;
    int bi = 0;
    for(int i = 0; i < (int) (sizeof(palette) / sizeof(palette[0])); ++i)
    {
        float dr = r - (float) palette[i][0];
        float dg = g - (float) palette[i][1];
        float db = b - (float) palette[i][2];
        float d = dr * dr + dg * dg + db * db;
        if(d < best) { best = d; bi = i; }
    }
    out[0] = palette[bi][0];
    out[1] = palette[bi][1];
    out[2] = palette[bi][2];
}

/* 绾圭悊鏁翠綋骞冲潎鑹诧細涓夎褰腑蹇冩伆濂借惤鍦ㄩ€忔槑鍖哄煙鏃跺厹搴曪紝閬垮厤鏁寸墖鍙橀粦銆?*/
static void texture_flat_color(const ZTexture &t, unsigned char out[4])
{
    static std::unordered_map<const void *, unsigned int> cache;
    const void *key = t.data.empty() ? nullptr : (const void *) t.data.data();
    auto it = key ? cache.find(key) : cache.end();
    if(it != cache.end())
    {
        unsigned int v = it->second;
        out[0] = (unsigned char) (v & 0xFF);
        out[1] = (unsigned char) ((v >> 8) & 0xFF);
        out[2] = (unsigned char) ((v >> 16) & 0xFF);
        out[3] = (unsigned char) ((v >> 24) & 0xFF);
        return;
    }
    double sum[4] = {0, 0, 0, 0};
    long n = 0;
    for(int y = 0; y < t.height; y += 4)
        for(int x = 0; x < t.width; x += 4)
        {
            size_t at = ((size_t) y * (size_t) t.width + (size_t) x) * 4;
            if(at + 3 >= t.data.size()) continue;
            if(t.data[at + 3] < 12) continue;
            for(int c = 0; c < 4; ++c) sum[c] += t.data[at + (size_t) c];
            ++n;
        }
    if(n == 0) { out[0] = out[1] = out[2] = 32; out[3] = 255; return; }
    for(int c = 0; c < 4; ++c) out[c] = (unsigned char) std::min(255.0, sum[c] / (double) n);
    unsigned int packed = (unsigned) out[0] | ((unsigned) out[1] << 8) |
                          ((unsigned) out[2] << 16) | ((unsigned) out[3] << 24);
    if(key) cache[key] = packed;
}

/* Zdog 妯″紡锛氫竴涓墿浣撳彧鍙栦竴涓腑闂磋壊锛屾暣鍧楄鐩栵紝涓嶅仛绾圭悊缁嗚妭銆?
 * 浣庨ケ鍜岀殑鐏伴奔鎸夌汗鐞嗘寚閽堝垎閰嶄竴缁?Zdog 褰╄壊锛涘叾浣欎繚鐣欑墿浣撴湰鑹诧紝
 * 鍙妸楗卞拰搴﹀拰鏄庡害鎷夊埌 Zdog 鐨勫钩娑傚尯闂淬€?*/
static void zdog_gray_ramp(float lum, unsigned char out[3])
{
    static const unsigned char ramp[][3] = {
        { 54,  62,  92}, { 52, 120, 118}, { 126, 158, 150}, { 232, 218, 184}
    };
    int i = lum < 0.25f ? 0 : (lum < 0.48f ? 1 : (lum < 0.70f ? 2 : 3));
    out[0] = ramp[i][0]; out[1] = ramp[i][1]; out[2] = ramp[i][2];
}

static void zdog_vivid(float r, float g, float b, unsigned long long seed, unsigned char out[3])
{
    if(r < 0) r = 0; if(g < 0) g = 0; if(b < 0) b = 0;
    if(r > 255) r = 255; if(g > 255) g = 255; if(b > 255) b = 255;
    float mx = std::max(r, std::max(g, b)) / 255.0f;
    float mn = std::min(r, std::min(g, b)) / 255.0f;
    float sat = mx > 1e-4f ? (mx - mn) / mx : 0.0f;
    if(sat < 0.16f)
    {
        if(!seed) { zdog_gray_ramp(mx, out); return; }
        static const unsigned char fish[][3] = {
            { 96, 132, 206}, {238, 176,  84}, {232, 122, 104},
            {104, 190, 172}, {164, 148, 212}, {138, 190, 120}
        };
        int i = (int) ((seed * 2654435761ull >> 4) % (sizeof(fish) / sizeof(fish[0])));
        out[0] = fish[i][0]; out[1] = fish[i][1]; out[2] = fish[i][2];
        return;
    }
    float gray = (r + g + b) / 3.0f;
    float scale = 0.55f / sat;
    float c[3] = {gray + (r - gray) * scale, gray + (g - gray) * scale, gray + (b - gray) * scale};
    float cmax = std::max(c[0], std::max(c[1], c[2]));
    if(cmax < 1e-4f) { zdog_gray_ramp(mx, out); return; }
    float k = 0.72f * 255.0f / cmax;
    for(int i = 0; i < 3; ++i)
    {
        float v = c[i] * k;
        out[i] = (unsigned char) std::max(0.0f, std::min(255.0f, v));
    }
}

static void zdog_texture_color(const ZTexture &t, float tr, float tg, float tb, float gain,
                               unsigned char out[3])
{
    unsigned char fc[4] = {255, 255, 255, 255};
    texture_flat_color(t, fc);
    unsigned long long seed = g_zdog_object_seed;
    if(!seed && !t.data.empty()) seed = (unsigned long long) (size_t) t.data.data();
    zdog_vivid((float) fc[0] * tr * gain, (float) fc[1] * tg * gain,
               (float) fc[2] * tb * gain, seed, out);
}

static void zdog_lit_color(const float c[3][3], unsigned char out[3])
{
    float r = (c[0][0] + c[1][0] + c[2][0]) / 3.0f * 255.0f;
    float g = (c[0][1] + c[1][1] + c[2][1]) / 3.0f * 255.0f;
    float b = (c[0][2] + c[1][2] + c[2][2]) / 3.0f * 255.0f;
    zdog_vivid(r, g, b, 0, out);
}

static bool find_sampler_unit(const ZProgram &p, GLuint &texture)
{
    /* 閫?棰滆壊璐村浘"鐨勪紭鍏堢骇锛?
     *   1) 鍚嶅瓧閲屽甫 diffuse 鐨?2D 璐村浘锛堥奔/娌?鍙板骇杩欑被 PBR 绋嬪簭锛岄鑹查兘鏉ヨ嚜瀹冿級锛?
     *   2) samplerCube锛堝ぉ绌虹洅锛屼互鍙婃病鏈?diffuse 鐨勭幓鐠冮偅涓€閬嶏級锛?
     *   3) 鍏跺畠浠绘剰鍙敤鐨?2D 璐村浘銆?
     * 涔嬪墠鎸?uniform 椤哄簭鎾炲埌璋佺畻璋侊紝缁撴灉楸硷紙鍚屾椂鎸傜潃 skybox锛夎鐢绘垚澶╃┖鐩掋€?
     * 娌欙紙鍙堟槸 diffuse 鍙堟槸 bump锛夎鐢绘垚娉曠嚎鍥俱€?*/
    for(int pass = 0; pass < 3; ++pass)
    {
        for(const ZUniform &u : p.uniforms)
        {
            const bool cube = (u.type == 0x8B60);
            if(pass <= 1 && cube != (pass == 1)) continue;
            if(pass == 2 && cube) continue;
            if(pass == 0 && u.name.find("diffuse") == std::string::npos) continue;
            int unit = u.i[0];
            if(unit < 0 || unit >= 8) unit = 0;
            if(cube)
            {
                texture = g_ctx.bound_cube[unit];
                auto it = g_ctx.textures.find(texture);
                if(it != g_ctx.textures.end() && it->second.is_cube && it->second.face_w[0] > 0)
                    return true;
                /* 绔嬫柟浣嶅浘鍙兘琚粦鍒板埆鐨?unit锛氬厛鎸?is_cube 鎵俱€?*/
                for(const auto &kv : g_ctx.textures)
                    if(kv.second.is_cube && kv.second.face_w[0] > 0)
                    {
                        texture = kv.first;
                        return true;
                    }
                continue;
            }
            texture = g_ctx.bound_texture[unit];
            auto it = g_ctx.textures.find(texture);
            if(it != g_ctx.textures.end() && it->second.width > 0 && it->second.height > 0)
                return true;
        }
    }
    return false;
}

static bool program_green_to_blue(const ZProgram &p)
{
    if(p.green_to_blue >= 0) return p.green_to_blue != 0;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end()) continue;
        const std::string &src = it->second.source;
        if(it->second.type == GL_FRAGMENT_SHADER &&
           src.find("c.g > 0.5") != std::string::npos &&
           src.find("vec3(0.0, 0.0, 1.0)") != std::string::npos) return true;
    }
    return false;
}

static bool program_adds_two_textures(const ZProgram &p)
{
    if(p.adds_two_textures >= 0) return p.adds_two_textures != 0;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end() || it->second.type != GL_FRAGMENT_SHADER) continue;
        const std::string &src = it->second.source;
        if(src.find("mainSampler") != std::string::npos &&
           src.find("secondSampler") != std::string::npos &&
           src.find("texture2D(mainSampler") != std::string::npos &&
           src.find("+") != std::string::npos) return true;
    }
    return false;
}

static const ZTexture *sampler_texture(const ZProgram &p, int ordinal)
{
    int seen = 0;
    for(const ZUniform &u : p.uniforms)
    {
        if(u.type != 0x8B5E && u.type != 0x8B60) continue;
        int unit = u.i[0];
        if(unit < 0 || unit >= 8) unit = 0;
        GLuint handle = g_ctx.bound_texture[unit];
        auto it = g_ctx.textures.find(handle);
        if(it != g_ctx.textures.end() && it->second.width > 0 && it->second.height > 0)
        {
            if(seen == ordinal) return &it->second;
            ++seen;
        }
    }
    return nullptr;
}

static const ZTexture *sampler_texture_unit(const ZProgram &p, int unit)
{
    for(const ZUniform &u : p.uniforms)
    {
        if(u.type != 0x8B5E && u.type != 0x8B60) continue;
        int uu = u.i[0];
        if(uu < 0 || uu >= 8) continue;
        if(uu != unit) continue;
        GLuint handle = g_ctx.bound_texture[uu];
        auto it = g_ctx.textures.find(handle);
        if(it != g_ctx.textures.end() && it->second.width > 0 && it->second.height > 0)
            return &it->second;
    }
    return nullptr;
}

static const ZTexture *bound_texture_at_unit(int unit)
{
    if(unit < 0 || unit >= 8) return nullptr;
    GLuint handle = g_ctx.bound_texture[unit];
    auto it = g_ctx.textures.find(handle);
    if(it != g_ctx.textures.end() && it->second.width > 0 && it->second.height > 0)
        return &it->second;
    return nullptr;
}

static size_t s_tex_pass_pixels = 0;

static float blend_factor(GLenum f, float src_a, float dst_a)
{
    switch(f)
    {
        case GL_ZERO: return 0.0f;
        case GL_ONE: return 1.0f;
        case GL_SRC_ALPHA: return src_a;
        case GL_ONE_MINUS_SRC_ALPHA: return 1.0f - src_a;
        case GL_DST_ALPHA: return dst_a;
        case GL_ONE_MINUS_DST_ALPHA: return 1.0f - dst_a;
        default: return 1.0f;
    }
}

/* ZCat 鐨勫儚绱犳渶缁堥兘钀藉湪 CPU 浣嶅浘锛涙贩鍚堝湪杩欓噷缁熶竴鍋氥€?
 * 鐩墠瑕嗙洊 ONE / ZERO / SRC_ALPHA / ONE_MINUS_SRC_ALPHA 鍥涚鏈€甯哥敤鍥犲瓙銆?*/
/* 娴偣閫氶亾 鈫?8 浣嶃€備袱娆℃瘮杈冩浛鎺?min+max 涓ゆ璋冪敤锛沗!(v > 0)` 椤哄甫鍚冩帀 NaN銆?*/
static inline unsigned char to8(float v)
{
    if(!(v > 0.0f)) return 0;
    if(v >= 255.0f) return 255;
    return (unsigned char) v;
}

static const bool s_count_store = std::getenv("ZCAT_COUNT_STORE") != nullptr;

static void store_pixel(Target &t, size_t idx, float r, float g, float b, float a)
{
    /* Partial color mask: merge the written channels into the existing pixel. */
    if(!(g_ctx.color_mask[0] && g_ctx.color_mask[1] && g_ctx.color_mask[2] && g_ctx.color_mask[3]))
    {
        unsigned char d[4];
        t.unpack(t.pixels[idx], &d[0], &d[1], &d[2], &d[3]);
        const unsigned char nv[4] = {to8(r), to8(g), to8(b), to8(a)};
        for(int ch = 0; ch < 4; ++ch) if(g_ctx.color_mask[ch]) d[ch] = nv[ch];
        t.pixels[idx] = t.pack(d[0], d[1], d[2], d[3]);
        return;
    }
    /* 瑕嗙洊鍐欏揩璺緞銆俠lend 鍏虫帀鏃跺繀鐒惰鐩栵紱鏍囧噯 alpha 娣峰悎锛圫RC_ALPHA /
     * ONE_MINUS_SRC_ALPHA锛変笅 a=255 鏃?sf=1.0銆乨f=0.0锛岀粨鏋滀笌瑕嗙洊鍐欑瓑浠枫€?
     * 杞厜鏍呴噷瀹炲績鍍忕礌鍗犱節鎴愪互涓婏紝璧拌繖鏉″氨涓嶅繀 unpack 鐩爣銆佷袱娆?blend_factor
     * 鐨?switch銆佸洓娆℃诞鐐规贩鍜屽洓娆?clamp 鈥斺€?閭ｆ槸姣忓儚绱犲嚑鍗佸懆鏈熺殑鍥哄畾寮€閿€锛?
     * 鍦ㄥ彧鏈?2D 寮曟搸鐨?SoC 涓婂氨鏄叏閮ㄦ垚鏈€?*/
    bool cover = !g_ctx.blend ||
                 (a >= 255.0f && g_ctx.blend_src == GL_SRC_ALPHA &&
                  g_ctx.blend_dst == GL_ONE_MINUS_SRC_ALPHA);
    if(cover)
    {
        if(s_count_store) g_stat_cover_px++;
        t.pixels[idx] = t.pack(to8(r), to8(g), to8(b),
                               g_ctx.blend ? (unsigned char) 255 : to8(a));
        return;
    }
    if(s_count_store) g_stat_blend_px++;
    unsigned char dr8, dg8, db8, da8;
    t.unpack(t.pixels[idx], &dr8, &dg8, &db8, &da8);
    float dr = (float) dr8, dg = (float) dg8, db = (float) db8, da = (float) da8;
    float sf = blend_factor(g_ctx.blend_src, a / 255.0f, da / 255.0f);
    float df = blend_factor(g_ctx.blend_dst, a / 255.0f, da / 255.0f);
    t.pixels[idx] = t.pack((unsigned char) std::max(0.0f, std::min(255.0f, r * sf + dr * df)),
                           (unsigned char) std::max(0.0f, std::min(255.0f, g * sf + dg * df)),
                           (unsigned char) std::max(0.0f, std::min(255.0f, b * sf + db * df)),
                           (unsigned char) std::max(0.0f, std::min(255.0f, a * sf + da * df)));
}

/* AA 寮€鍏冲彧璇讳竴娆＄幆澧冿紝閬垮厤閫愯 getenv 寮€閿€銆?*/
static bool zdog_aa_enabled()
{
    static int cached = -1;
    if(cached < 0) cached = std::getenv("ZCAT_ZDOG_NOAA") ? 0 : 1;
    return cached != 0;
}

/* 瑕嗙洊鐜囨贩鍚堬細AA 杈圭紭鍍忕礌銆俢ov=1 绛変环浜庣洿鎺ュ啓锛屽惁鍒欎笌宸叉湁鍍忕礌绾挎€ф彃鍊?
 * 锛坅lpha 淇濇寔鑳屾櫙鐨勶紝閬垮厤鍦ㄩ€忔槑缂撳啿涓婂彔鍔犲嚭濂囨€殑鍏夊湀锛夈€?*/
static void blend_pixel(Target &t, size_t idx, const unsigned char rgb[3], float cov)
{
    if(cov >= 0.998f)
    {
        store_pixel(t, idx, (float) rgb[0], (float) rgb[1], (float) rgb[2], 255.0f);
        return;
    }
    if(cov <= 0.0f) return;
    unsigned char dr8, dg8, db8, da8;
    t.unpack(t.pixels[idx], &dr8, &dg8, &db8, &da8);
    float k = cov, d = 1.0f - cov;
    t.pixels[idx] = t.pack(
        (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[0] * k + (float) dr8 * d)),
        (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[1] * k + (float) dg8 * d)),
        (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[2] * k + (float) db8 * d)),
        da8);
}

static bool uniform_vec4(const ZProgram &p, const char *name, float out[4]);static bool uniform_vec2(const ZProgram &p, const char *name, float out[2]);
static bool program_blur9(const ZProgram &p);

/* 离屏 pass 的深度缓冲快照（阴影贴图 page 需要拿它做深度比较） */
static std::vector<unsigned short> g_shadow_depth;
static int g_shadow_depth_w = 0, g_shadow_depth_h = 0;
/* 采样阴影深度：返回 [0,1] 深度（0 近 1 远），空像素（cleared）返回 1.0 表示没有遮挡物 */
static float shadow_depth_at(float u, float v)
{
    if(g_shadow_depth.empty() || g_shadow_depth_w <= 0 || g_shadow_depth_h <= 0) return 1.0f;
    int ix = (int) (u * (float) g_shadow_depth_w);
    int iy = (int) (v * (float) g_shadow_depth_h);
    if(ix < 0) ix = 0;
    if(iy < 0) iy = 0;
    if(ix >= g_shadow_depth_w) ix = g_shadow_depth_w - 1;
    if(iy >= g_shadow_depth_h) iy = g_shadow_depth_h - 1;
    /* 数组第 0 行是画面的顶行（GL 的第 h-1 行） */
    const int row = g_shadow_depth_h - 1 - iy;
    const unsigned short d16 = g_shadow_depth[(size_t) row * (size_t) g_shadow_depth_w + (size_t) ix];
    if(d16 >= 0xfffeu) return 1.0f;
    return (float) d16 / 65535.0f;
}
static void draw_textured(const ZProgram &p, const ZTexture &tex, float gain,
                          const float clip[3][4], const float uv[3][2],
                          const float tint[3][3], Target &t,
                          const ZTexture *tex2 = nullptr,
                          const float (*shadow_lc)[4] = nullptr,
                          const ZTexture *shadow_tex = nullptr)
{

    /* Depth state hoisted out of the pixel loop (see draw_lit): a switch on
     * depth_func per pixel is an indirect jump, and it dominated the fill cost. */
    const bool dt_on = g_ctx.depth_test;
    const bool dmask_on = g_ctx.depth_mask;
    const int df_id = (int) g_ctx.depth_func;
    const bool df_le = (df_id == GL_LESS || df_id == GL_LEQUAL);
    const bool df_never = (df_id == GL_NEVER);
    const bool df_greater = (df_id == GL_GREATER);
    const bool df_gequal = (df_id == GL_GEQUAL);
    const bool df_notequal = (df_id == GL_NOTEQUAL);
    const bool df_equal = (df_id == GL_EQUAL);    ProfAcc pa(g_prof_tex_ms);
    static const bool s_dbg_center = std::getenv("ZCAT_DEBUG_CENTER") != nullptr;
    static const bool s_dbg_sample = std::getenv("ZCAT_DEBUG_SAMPLE") != nullptr;
    /* 璇婃柇鐢細璺宠繃閫愬儚绱犻噰鏍凤紝鍙窇鍑犱綍/娣卞害/鍐欏儚绱狅紝鐢ㄦ潵鎶?閲囨牱璐?鍜?
     * "鍏夋爡楠ㄦ灦璐?鍒嗗紑閲忋€傜敓浜ц矾寰勪笂杩欐槸涓€涓父鍋囧垎鏀€?*/
    static const bool s_nosample = std::getenv("ZCAT_NO_SAMPLE") != nullptr;
    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    float x[3], y[3], z[3];
    for(int i = 0; i < 3; ++i)
    {
        if(clip[i][3] < 1e-5f) return;
        float nx, ny;
        zdog_ndc(clip[i], nx, ny);
        x[i] = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
        y[i] = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
        z[i] = clip[i][2] / clip[i][3];
    }
    int minx = std::max(0, (int) std::floor(std::min(x[0], std::min(x[1], x[2]))));
    int maxx = std::min(t.width - 1, (int) std::ceil(std::max(x[0], std::max(x[1], x[2]))));
    int miny = std::max(0, (int) std::floor(std::min(y[0], std::min(y[1], y[2]))));
    int maxy = std::min(t.height - 1, (int) std::ceil(std::max(y[0], std::max(y[1], y[2]))));
    if(minx > maxx || miny > maxy) return;
    float d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
    if(std::fabs(d) < 1e-6f) return;
    /* 閲嶅績鍧愭爣鍙樊涓€涓父鏁扮殑鍊掓暟锛氭瘡鍍忕礌闄や袱娆℃槸绾氮璐癸紝涔樺€掓暟鍗冲彲銆?*/
    float inv_d = 1.0f / d;
    /* 椤剁偣鑹蹭笁椤剁偣鐩稿悓锛堢粷澶у鏁?draw 閮芥槸锛夋椂涓嶅繀閫愬儚绱犳彃鍊笺€?*/
    const bool tint_flat = (tint[0][0] == tint[1][0] && tint[0][0] == tint[2][0] &&
                            tint[0][1] == tint[1][1] && tint[0][1] == tint[2][1] &&
                            tint[0][2] == tint[1][2] && tint[0][2] == tint[2][2]);
    const float ca = p.color[3] > 0 ? p.color[3] : 1.0f;
    const bool depth_on = g_ctx.depth_test;
    const GLenum dfunc = g_ctx.depth_func;
    const bool depth_write = g_ctx.depth_mask;
    unsigned short *zbuf = g_ctx.lit_depth.empty() ? nullptr : g_ctx.lit_depth.data();
    bool green_to_blue = program_green_to_blue(p);
    bool add_two_textures = program_adds_two_textures(p);
    bool blur9 = program_blur9(p);
    float blur_size[2] = {0, 0};
    float blur_sub[4] = {0, 0, 0, 0};
    if(blur9)
    {
        uniform_vec2(p, "blurSize", blur_size);
        uniform_vec4(p, "subtract", blur_sub);
    }
    bool cube_sampler = false;
    bool has_2d_sampler = false;
    bool has_diffuse = false;
    for(const ZUniform &u : p.uniforms)
    {
        if(u.type == 0x8B60) cube_sampler = true;
        if(u.type == 0x8B5E)
        {
            has_2d_sampler = true;
            if(u.name.find("diffuse") != std::string::npos) has_diffuse = true;
        }
    }
    /* 鐜荤拑/姘撮偅涓€閬嶏紙fishtank 鐨?glassFragmentShader锛夊悓鏃舵寕鐫€ skybox 涓?
     * bumpSampler銆佹病鏈?diffuseSampler銆傚畠鐨?alpha 鏄潬鍙嶅皠浜害绠楀嚭鏉ョ殑锛?
     * 寮曟搸绠椾笉鍑鸿〃杈惧紡锛岃繖閲屾寜"绋€钖勬按鑶?缁欏浐瀹氶€忔槑搴︼紝鍚﹀垯鏁寸几浼氳瀹冪洊姝汇€?*/
    const bool glass_like = cube_sampler && has_2d_sampler && !has_diffuse;

    bool flat = flat_mode();
    unsigned char flatc[3] = {255, 255, 255};
    if(flat)
    {
        unsigned char fc[4] = {255, 255, 255, 255};
        texture_flat_color(tex, fc);
        /* 鍙栦笁瑙掑舰涓変釜 tint 鐨勫钩鍧囷紝淇濈暀鏁翠綋鏌撹壊浣嗕笉鍐嶉€愬儚绱犳彃鍊笺€?*/
        float tr = (tint[0][0] + tint[1][0] + tint[2][0]) / 3.0f;
        float tg = (tint[0][1] + tint[1][1] + tint[2][1]) / 3.0f;
        float tb = (tint[0][2] + tint[1][2] + tint[2][2]) / 3.0f;
        if(zdog_mode())
            zdog_texture_color(tex, tr, tg, tb, gain, flatc);
        else
            flat_rgb((float) fc[0] * tr * gain, (float) fc[1] * tg * gain,
                     (float) fc[2] * tb * gain, flatc);
    }
    size_t dbg_px = 0, dbg_pass = 0;
    /* 娣卞害缂撳啿灏哄妫€鏌ュ繀椤绘斁鍦ㄥ儚绱犲惊鐜锛氬畠鐨勬潯浠朵笌鍍忕礌鏃犲叧锛?
     * 鏀惧湪鏈€鍐呭眰绛変簬姣忓儚绱犲仛涓€娆?size 姣旇緝锛堝昂瀵告姈鍔ㄦ椂杩樹細鏁村潡閲嶅垎閰嶏級銆?*/
    const size_t depth_n = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.lit_depth.size() != depth_n) { g_ctx.lit_depth.assign(depth_n, 0xffffu); g_hiz_dirty = true; }
    /* 閫愬儚绱犵敤鍒扮殑鎺㈡祴鍏ㄩ儴鎻愬埌寰幆澶栵細getenv 姣忔閮借鎵幆澧冨潡锛?
     * frag_plan_ok 瑕佺幇瑙ｆ瀽鐫€鑹插櫒婧愮爜銆乧ube_direction 瑕佹寜鍚嶅瓧鏌?uniform锛?
     * 鏀惧湪鏈€鍐呭眰鐨勭粨鏋滄槸"澶╃┖鐩?2 涓笁瑙掑舰璺?13 绉?銆?
     * 锛堣繖姝ｆ槸 fishtank / city 杩欑被 1024 鐢诲竷椤?fps=0 鐨勭洿鎺ュ師鍥犮€傦級 */
    const bool dbg_cube_env     = std::getenv("ZCAT_DEBUG_CUBE") != nullptr;
    const bool dbg_pix_env      = std::getenv("ZCAT_DEBUG_PIX") != nullptr;
    const bool dbg_pixb_env     = std::getenv("ZCAT_DEBUG_PIXB") != nullptr;
    const bool dbg_firstpix_env = std::getenv("ZCAT_DEBUG_FIRSTPIX") != nullptr;
    const bool plan_ok_cache    = frag_plan_ok(p);
    const float *cd_msimple = find_mat4(p, {"viewDirectionProjectionInverse",
                                            "u_viewDirectionProjectionInverse"});
    const float *cd_mp = find_mat4(p, {"viewProjectionInverse", "u_viewProjectionInverse"});
    const float *cd_vi = find_mat4(p, {"viewInverse", "u_viewInverse"});
    /* fishtank 的折射天空盒：同时声明 tankRadiusSquared / tankRefractionRatio 才算，
     * 避免误伤普通天空盒。 */
    const ZUniform *rf_sq = find_uniform_f(p, "tankRadiusSquared");
    const ZUniform *rf_ratio = find_uniform_f(p, "tankRefractionRatio");
    const bool refract_sky = (rf_sq != nullptr && rf_ratio != nullptr && tex.is_cube);
    /* halo：多趟 ping-pong 的轮廓 pass。片元着色器自己按 screen_position 采样 tex0/tex1，
     * 再按 sign*(length(view_position)+alpha) 或 dot(line,view_position)+line.z 的
     * smoothstep 权重混合。引擎原来只按通用 uv 采一张图，整屏就成斜条纹。 */
    bool halo_prog = false, halo_circle = false;
    float halo_alpha = 0.0f, halo_sign = 1.0f, halo_blur = 0.0f;
    float halo_line[3] = {0.0f, 0.0f, 0.0f};
    float halo_t[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    const ZTexture *halo_tex0 = nullptr, *halo_tex1 = nullptr;
    for(GLuint sid : p.shaders)
    {
        auto sit = g_ctx.shaders.find(sid);
        if(sit == g_ctx.shaders.end() || sit->second.type != GL_FRAGMENT_SHADER) continue;
        const std::string &fsrc = sit->second.source;
        if(fsrc.find("smoothstep(-line_width - blur") == std::string::npos) continue;
        halo_prog = true;
        halo_circle = fsrc.find("length(view_position)") != std::string::npos;
        break;
    }
    if(halo_prog)
    {
        uniform_vec3(p, "line", halo_line);
        uniform_scalar(p, "alpha", halo_alpha);
        uniform_scalar(p, "sign", halo_sign);
        uniform_scalar(p, "blur", halo_blur);
        if(const float *mt = find_mat2(p, {"view_transform", "u_view_transform"}))
            std::memcpy(halo_t, mt, sizeof halo_t);
        int unit0 = -1, unit1 = -1;
        for(const ZUniform &u : p.uniforms)
        {
            if(u.type != 0x8B5E) continue;
            if(u.name == "tex0") unit0 = u.i[0];
            else if(u.name == "tex1") unit1 = u.i[0];
        }
        if(unit0 >= 0 && unit0 < 8)
        {
            auto it = g_ctx.textures.find(g_ctx.bound_texture[unit0]);
            if(it != g_ctx.textures.end()) halo_tex0 = &it->second;
        }
        if(unit1 >= 0 && unit1 < 8)
        {
            auto it = g_ctx.textures.find(g_ctx.bound_texture[unit1]);
            if(it != g_ctx.textures.end()) halo_tex1 = &it->second;
        }
        static int s_halo_logs = 0;
        if(s_halo_logs < 4)
        {
            ++s_halo_logs;
            std::fprintf(stderr, "[halo-pass] prog=%u circle=%d alpha=%.3f sign=%.2f blur=%.3f "
                         "tex0=%d tex1=%d\n",
                         g_ctx.current_program, halo_circle ? 1 : 0, halo_alpha, halo_sign,
                         halo_blur, halo_tex0 ? 1 : 0, halo_tex1 ? 1 : 0);
        }
    }
    for(int py = miny; py <= maxy; ++py)
        for(int px = minx; px <= maxx; ++px)
        {
            ++dbg_px;
            float fx = (float) px + 0.5f, fy = (float) py + 0.5f;
            float w0 = ((y[1] - y[2]) * (fx - x[2]) + (x[2] - x[1]) * (fy - y[2])) * inv_d;
            float w1 = ((y[2] - y[0]) * (fx - x[2]) + (x[0] - x[2]) * (fy - y[2])) * inv_d;
            float w2 = 1.0f - w0 - w1;
            if(w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;
            ++dbg_pass;
            float zz = z[0] * w0 + z[1] * w1 + z[2] * w2;
            unsigned short depth = (unsigned short) std::max(0.0f, std::min(65535.0f,
                (zz * 0.5f + 0.5f) * 65535.0f));
            size_t di = (size_t) py * (size_t) t.width + (size_t) px;
            if(dt_on && !s_nodepth)
            {
                unsigned short old = g_ctx.lit_depth[di];
                bool pass;
                if(df_le) pass = depth <= old + 1;
                else if(df_never) pass = false;
                else if(df_greater) pass = depth > old;
                else if(df_gequal) pass = depth >= old;
                else if(df_notequal) pass = depth != old;
                else if(df_equal) pass = (depth > old ? depth - old : old - depth) <= 1;
                else pass = true;
                if(!pass) continue;
                if(dmask_on) { g_ctx.lit_depth[di] = depth; g_hiz_dirty = true; }
            }
            float u = uv[0][0] * w0 + uv[1][0] * w1 + uv[2][0] * w2;
            float v = uv[0][1] * w0 + uv[1][1] * w1 + uv[2][1] * w2;
            /* 澶╃┖鐩掔殑 varying v_position 灏辨槸椤剁偣 position 鏈韩锛堥《鐐圭潃鑹插櫒閲?
             * gl_Position = position銆乿_position = position锛夛紝鎵€浠ユ彃鍊?clip 涓変釜
             * 鍒嗛噺灏卞緱鍒板師鏍风殑 v_position锛寊 涔熷甫鐫€骞抽潰琚?reorient 鍚庣殑鍊炬枩銆?*/
            float vpos[4];
            for(int k = 0; k < 4; ++k)
                vpos[k] = clip[0][k] * w0 + clip[1][k] * w1 + clip[2][k] * w2;
            if(s_dbg_center &&
               px == t.width / 2 && py == t.height / 2)
                std::fprintf(stderr, "[zcat-center] prog=%u u=%.4f v=%.4f w=%.3f,%.3f,%.3f uv0=%.2f,%.2f uv1=%.2f,%.2f uv2=%.2f,%.2f\n",
                             g_ctx.current_program, u, v, w0, w1, w2,
                             uv[0][0], uv[0][1], uv[1][0], uv[1][1], uv[2][0], uv[2][1]);
            /* samplerCube 娌℃湁閫愰《鐐?uv锛涚敤瀹冨仛澶╃┖鐩掓椂锛屾妸褰撳墠灞忓箷浣嶇疆鏄犲皠鍒?
             * 淇濈暀鐨勯偅涓€闈㈢汗鐞嗭紝鑷冲皯鑳藉緱鍒拌繛缁殑澶╃┖鐢婚潰銆?*/
            /* samplerCube 璧扮湡姝ｇ殑鏂瑰悜閲囨牱锛堣涓嬮潰 if 閾撅級锛屼笉鍐嶆妸灞忓箷鍧愭爣
             * 褰撴垚"鏌愪竴寮犻潰"鐨?uv銆?*/
            unsigned char c[4];
            if(s_nosample)
            {
                c[0] = 200; c[1] = 200; c[2] = 200; c[3] = 255;
            }
            else if(blur9)
            {
                static const float wts[9] = {0.05f, 0.09f, 0.12f, 0.15f, 0.16f, 0.15f, 0.12f, 0.09f, 0.05f};
                float sum[4] = {0, 0, 0, 0};
                for(int tap = 0; tap < 9; ++tap)
                {
                    int k = tap - 4;
                    unsigned char s[4];
                    sample_texture(tex, u + (float) k * blur_size[0], v + (float) k * blur_size[1], s);
                    for(int q = 0; q < 4; ++q) sum[q] += (float) s[q] * wts[tap];
                }
                for(int q = 0; q < 4; ++q)
                {
                    float value = sum[q] - blur_sub[q] * 255.0f;
                    c[q] = (unsigned char) std::min(255.0f, std::max(0.0f, value));
                }
            }
            else if(plan_ok_cache && !(cube_sampler && tex.is_cube))
            {
                /* 鑳借鍑烘潵鐨勭墖鍏冪潃鑹插櫒锛氭寜 uniform / varying / texture2D 姹傚€硷紝
                 * 涓嶅啀"鎶婃暣寮犺创鍥剧洿鎺ュ綋鏈€缁堥鑹?銆備笅娓哥殑 tint/gain 浠嶇劧鐓т箻銆?*/
                float fo[4];
                frag_plan_eval(p, u, v, tex, fo);
                for(int k = 0; k < 4; ++k)
                    c[k] = (unsigned char) std::max(0.0f, std::min(255.0f, fo[k] * 255.0f));
            }
            else if(cube_sampler && tex.is_cube)
            {
                static int s_cube_logs = 0, s_cube_fail = 0;
                float dir[3];
                if(refract_sky &&
                   refract_sky_sample(tex, cd_msimple, cd_mp, cd_vi, vpos,
                                      rf_sq->f[0], rf_ratio->f[0], c))
                {
                    /* 折射天空盒自己算完颜色（含 murk 混合），不再走平直方向采样 */
                }
                else if(cube_direction_pre(cd_msimple, cd_mp, cd_vi, vpos, dir))
                {
                    if(dbg_cube_env && s_cube_logs < 6)
                    {
                        ++s_cube_logs;
                        std::fprintf(stderr, "[cube-hit] prog=%u dir=%.3f,%.3f,%.3f px=%d py=%d\n",
                                     g_ctx.current_program, dir[0], dir[1], dir[2], px, py);
                    }
                    sample_cube(tex, dir, c);
                    if(glass_like)
                    {
                        /* 鍙嶅皠鑹插亸鐏?鈫?鎸?shader 閲?waterAmount=0.2 鎺烘按鑹诧紝骞舵妸
                         * alpha 鍘嬪埌姘磋啘鐨勫帤搴︼紝璁╃几閲岀殑楸?娌欓€忓嚭鏉ャ€?*/
                        float rr = c[0] * 0.82f;
                        float gg2 = c[1] * 0.82f + 46.0f;
                        float bb = c[2] * 0.82f + 51.0f;
                        c[0] = (unsigned char) std::min(255.0f, rr);
                        c[1] = (unsigned char) std::min(255.0f, gg2);
                        c[2] = (unsigned char) std::min(255.0f, bb);
                        c[3] = 150;
                    }
                }
                else
                {
                    if(dbg_cube_env && s_cube_fail < 6)
                    {
                        ++s_cube_fail;
                        std::fprintf(stderr, "[cube-nodir] prog=%u px=%d py=%d\n",
                                     g_ctx.current_program, px, py);
                    }
                    sample_texture(tex,
                                   (float) (px - vx) / (float) std::max(1, vw),
                                   (float) (py - vy) / (float) std::max(1, vh), c);
                }
            }
            else if(halo_prog)
            {
                float ww = vpos[3] != 0.0f ? vpos[3] : 1.0f;
                float sx = vpos[0] / ww, sy = vpos[1] / ww;
                float tu = 0.5f * sx + 0.5f, tv = 0.5f * sy + 0.5f;
                unsigned char c0[4] = {0, 0, 0, 0}, c1[4] = {0, 0, 0, 0};
                sample_texture(halo_tex0 ? *halo_tex0 : tex, tu, tv, c0);
                sample_texture(halo_tex1 ? *halo_tex1 : tex, tu, tv, c1);
                float vxp = halo_t[0] * sx + halo_t[2] * sy;
                float vyp = halo_t[1] * sx + halo_t[3] * sy;
                float vv = halo_circle
                    ? halo_sign * (std::sqrt(vxp * vxp + vyp * vyp) + halo_alpha)
                    : halo_line[0] * vxp + halo_line[1] * vyp + halo_line[2];
                auto sstep = [](float e0, float e1, float x) {
                    if(std::fabs(e1 - e0) < 1e-9f) return x < e0 ? 0.0f : 1.0f;
                    float tt = (x - e0) / (e1 - e0);
                    tt = std::max(0.0f, std::min(1.0f, tt));
                    return tt * tt * (3.0f - 2.0f * tt);
                };
                float lw = 3.0f * halo_blur;
                float mix1 = 1.0f - sstep(-lw - halo_blur, -lw, vv);
                float mix2 = sstep(lw, lw + halo_blur, vv);
                for(int k = 0; k < 3; ++k)
                {
                    float value = mix1 * (float) c0[k] + mix2 * (float) c1[k];
                    c[k] = (unsigned char) std::max(0.0f, std::min(255.0f, value));
                }
                c[3] = 255;
            }
            else
                sample_texture(tex, u, v, c);
            if(s_dbg_sample)
            {
                static int s_sample_logs = 0;
                static int s_center_logs = 0;
                bool center = (px == t.width / 2 && py == t.height / 2);
                if((center && s_center_logs < 200) || (!center && s_sample_logs < 64))
                {
                    if(center) ++s_center_logs;
                    else ++s_sample_logs;
                    std::fprintf(stderr, "[zcat-sample] prog=%u uv=%.3f,%.3f rgba=%u,%u,%u,%u tex=%u size=%dx%d\n",
                                 g_ctx.current_program, u, v, c[0], c[1], c[2], c[3], 0u, tex.width, tex.height);
                }
            }
            /* 绗簩寮犻噰鏍峰櫒鍙湪"鐫€鑹插櫒鐪熺殑鎶婁袱寮犺创鍥剧浉鍔?鐨勭▼搴忛噷鍙備笌棰滆壊銆?
             * 娉曠嚎/鍑瑰嚫璐村浘锛坒ishtank 鐨?bumpSampler銆乻and-nmap锛夊彧璇ユ壈鍔ㄧ潃鑹诧紝
             * 涔樿繘棰滆壊浼氭妸绫宠壊娌欏湴鏌撴垚绱壊鈥斺€旇繖鏄箣鍓嶆矙鍦?楸艰韩棰滆壊鍙戦潚鍙戠传鐨勬牴鍥犮€?*/
            if(tex2 && add_two_textures)
            {
                unsigned char c2[4];
                sample_texture(*tex2, u, v, c2);
                for(int k = 0; k < 4; ++k)
                {
                    if(add_two_textures)
                        c[k] = (unsigned char) std::min(255u, (unsigned) c[k] + (unsigned) c2[k]);
                    else
                        c[k] = (unsigned char) (((unsigned) c[k] * (unsigned) c2[k] + 127u) / 255u);
                }
            }
            if(green_to_blue && c[1] > 127) { c[0] = 0; c[1] = 0; c[2] = 255; }
            float r = (float) c[0] * (tint[0][0] * w0 + tint[1][0] * w1 + tint[2][0] * w2) * gain;
            float gg = (float) c[1] * (tint[0][1] * w0 + tint[1][1] * w1 + tint[2][1] * w2) * gain;
            float b = (float) c[2] * (tint[0][2] * w0 + tint[1][2] * w1 + tint[2][2] * w2) * gain;
            if(flat)
            {
                /* 骞虫秱锛歊GB 鍥哄畾涓轰笁瑙掑舰浠ｈ〃鑹诧紝鍙繚鐣欑汗鐞?alpha 浣滀负杞粨銆?*/
                r = (float) flatc[0];
                gg = (float) flatc[1];
                b = (float) flatc[2];
            }
            float a = (float) c[3] * (p.color[3] > 0 ? p.color[3] : 1.0f);
            if(dbg_pix_env)
            {
                static int s_pix_n = 0;
                if(s_pix_n < 40)
                {
                    s_pix_n++;
                    std::fprintf(stderr, "[pix] px=%d py=%d c=%d,%d,%d,%d tint=%.2f,%.2f,%.2f gain=%.2f flat=%d r=%.1f g=%.1f b=%.1f a=%.1f\n",
                                 px, py, c[0], c[1], c[2], c[3], tint[0][0], tint[1][1], tint[2][2], gain,
                                 flat ? 1 : 0, r, gg, b, a);
                }
            }
            if(dbg_firstpix_env && px == minx && py == miny)
            {
                static int s_fp = 0;
                if(s_fp < 260)
                {
                    ++s_fp;
                    std::fprintf(stderr,
                        "[firstpix] %d prog=%u tex=%dx%d slot0=%u slot1=%u u=%.3f v=%.3f c=%d,%d,%d,%d "
                        "tint=%.2f,%.2f,%.2f gain=%.2f out=%.1f,%.1f,%.1f\n",
                        s_fp, g_ctx.current_program, tex.width, tex.height,
                        g_ctx.bound_texture[0], g_ctx.bound_texture[1], u, v,
                        c[0], c[1], c[2], c[3],
                        tint[0][0], tint[1][1], tint[2][2], gain, r, gg, b);
                }
            }
            if(dbg_pixb_env &&
               px == vx + vw / 2 && py == vy + (vh * 3) / 4)
            {
                static std::vector<GLuint> s_pb;
                if(std::find(s_pb.begin(), s_pb.end(), g_ctx.current_program) == s_pb.end())
                {
                    s_pb.push_back(g_ctx.current_program);
                    std::fprintf(stderr,
                        "[pixb] prog=%u px=%d py=%d c=%d,%d,%d,%d tint=%.2f,%.2f,%.2f gain=%.2f "
                        "u=%.3f v=%.3f r=%.1f g=%.1f b=%.1f\n",
                        g_ctx.current_program, px, py, c[0], c[1], c[2], c[3],
                        tint[0][0], tint[1][1], tint[2][2], gain, u, v, r, gg, b);
                }
            }
            /* columns 这类“深度打包阴影”的读取：解包阴影贴图、与 v_lightCoord 比，硬阴影压暗 */
            if(shadow_lc && shadow_tex && shadow_tex->width > 0)
            {
                float lcx = shadow_lc[0][0] * w0 + shadow_lc[1][0] * w1 + shadow_lc[2][0] * w2;
                float lcy = shadow_lc[0][1] * w0 + shadow_lc[1][1] * w1 + shadow_lc[2][1] * w2;
                float lcz = shadow_lc[0][2] * w0 + shadow_lc[1][2] * w1 + shadow_lc[2][2] * w2;
                float lcw = shadow_lc[0][3] * w0 + shadow_lc[1][3] * w1 + shadow_lc[2][3] * w2;
                unsigned char sc[4];
                sample_texture(*shadow_tex, lcx * 0.5f + 0.5f, 1.0f - (lcy * 0.5f + 0.5f), sc);
                float sd = ((float) sc[0] / 255.0f) / 1677216.0f + ((float) sc[1] / 255.0f) / 65536.0f +
                           ((float) sc[2] / 255.0f) / 256.0f + (float) sc[3] / 255.0f;
                /* 页面原式 (1-z)/w 与写入侧 0.5*ndc+0.5 不同量纲（正好是 2*(1-packed)），
                 * 照抄会把“更远的遮挡物”判成阴影。这里按标准阴影映射比较同量纲深度。
                 * 优先用引擎自己的 16bit 深度快照（RGBA 打包只有 8bit/通道，噪声大）。 */
                bool no_occluder = (sc[0] == 0 && sc[1] == 0 && sc[2] == 0);
                if(!g_shadow_depth.empty() && g_shadow_depth_w == shadow_tex->width &&
                   g_shadow_depth_h == shadow_tex->height)
                {
                    float u = lcx * 0.5f + 0.5f, v = lcy * 0.5f + 0.5f;
                    if(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f)
                    {
                        sd = shadow_depth_at(u, v);
                        no_occluder = (sd >= 1.0f);
                    }
                    else sd = 1.0f;
                }
                const bool in_lc = (lcx > -1.0f && lcx < 1.0f && lcy > -1.0f && lcy < 1.0f);
                float objd = (std::fabs(lcw) > 1e-9f) ? 0.5f * (lcz / lcw) + 0.5f : 1.0f;
                float sh = (!no_occluder && in_lc && sd + 0.0015f < objd) ? 1.0f : 0.0f;
                float mul = 1.0f - 0.65f * sh;
                r *= mul;
                gg *= mul;
                b *= mul;
            }
            store_pixel(t, (size_t) py * (size_t) t.width + (size_t) px, r, gg, b, a);
        }
    static const bool s_dbg_bbox = std::getenv("ZCAT_DEBUG_BBOX") != nullptr;
    if(s_dbg_bbox)
        std::fprintf(stderr, "[zcat-texbbox] bbox_px=%zu pass_px=%zu\n", dbg_px, dbg_pass);
    s_tex_pass_pixels += dbg_pass;
}

static bool program_point_light(const ZProgram &p)
{
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end()) continue;
        if(it->second.source.find("pointLight") != std::string::npos ||
           it->second.source.find("outLightQD") != std::string::npos) return true;
    }
    /* blob 鐨?marching_cube 鐫€鑹插櫒涓嶇敤 tdl 閭ｅ pointLight锛岃€屾槸鑷繁绠?
     *   ambient = mix(u_ambientDown, u_ambientUp, ...) + light*u_lightColor + glare
     * 鍙寜 p->color 骞虫秱浼氬緱鍒颁竴鏁村潡杩戦粦鐨勭悆锛涜繖閲屾妸瀹冧篃褰掑埌椤剁偣鍏夌収璺緞锛?
     * 鑷冲皯鑳藉緱鍒版湁鏄庢殫杩囨浮鐨勭悆浣擄紙棰滆壊閲忕骇涓庡弬鑰冨浘涓€鑷达級銆?*/
    bool has_light_color = false, has_light_dir = false, has_normal_attr = false;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end()) continue;
        const std::string &src = it->second.source;
        if(src.find("u_lightColor") != std::string::npos) has_light_color = true;
        if(src.find("u_lightDir") != std::string::npos) has_light_dir = true;
        if(src.find("v_normal") != std::string::npos) has_normal_attr = true;
    }
    if(has_light_color && has_light_dir && has_normal_attr) return true;
    return false;
}

static bool program_tdl_lit(const ZProgram &p)
{
    /* tdl 鐨?base 鐫€鑹插櫒锛坉ynamic-cubemap 鐨勭悆浣撱€乫ishtank 绛夊椤甸€氱敤锛夛細
     *   鐗囧厓  litR = lit(dot(normal, surfaceToLight), dot(normal, half), shininess)
     *         color = lightColor*0.1 + 0.9*lightColor*(litR.y + specular*litR.z*specularFactor)
     * 椤剁偣  varying v_surfaceToLight / v_surfaceToView
     * 瀹冩病鏈?pointLight 鍏抽敭瀛楋紝浠ュ墠鐩存帴鎺夎繘骞虫秱璺緞锛屾暣鍧楃悆琚秱鎴愰《鐐硅壊锛堥粦锛夈€?*/
    bool frag_lit = false, has_light_color = false, frag_stl = false, vert_stl = false;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end()) continue;
        const std::string &src = it->second.source;
        if(it->second.type == GL_FRAGMENT_SHADER)
        {
            if(src.find("vec4 lit(") != std::string::npos ||
               src.find("lit(dot(") != std::string::npos) frag_lit = true;
            if(src.find("lightColor") != std::string::npos) has_light_color = true;
            if(src.find("v_surfaceToLight") != std::string::npos) frag_stl = true;
        }
        else if(src.find("v_surfaceToLight") != std::string::npos) vert_stl = true;
    }
    return frag_lit && has_light_color && frag_stl && vert_stl;
}

static bool program_env_reflect(const ZProgram &p)
{
    /* tdl 鐨?env 鐫€鑹插櫒锛歡l_FragColor = textureCube(envMap, -reflect(surfaceToView, normal))
     * 鐢ㄤ簬鎶婂姩鎬佺珛鏂逛綋璐村浘褰撻暅瀛愯创鍦ㄧ悆闈笂銆?*/
    bool has_cube = false, has_reflect = false;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end() || it->second.type != GL_FRAGMENT_SHADER) continue;
        const std::string &src = it->second.source;
        if(src.find("samplerCube") != std::string::npos) has_cube = true;
        if(src.find("reflect(") != std::string::npos) has_reflect = true;
    }
    return has_cube && has_reflect;
}

/* columns 这类“把深度打包成 RGBA 写进阴影贴图”的 pass：
 *   depth = gl_FragCoord.z / gl_FragCoord.w;  gl_FragColor = fract(shift * depth) */
static bool program_shadow_write(const ZProgram &p)
{
    bool frag_coord = false, has_fract = false;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end() || it->second.type != GL_FRAGMENT_SHADER) continue;
        const std::string &src = it->second.source;
        if(src.find("gl_FragCoord") != std::string::npos) frag_coord = true;
        if(src.find("fract(") != std::string::npos) has_fract = true;
    }
    return frag_coord && has_fract;
}

/* columns 的阴影读取 pass：片元里解包 depthSampler 并与 v_lightCoord 比较 */
static bool program_shadow_read(const ZProgram &p)
{
    bool has_depth_sampler = false, has_light_coord = false;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end()) continue;
        const std::string &src = it->second.source;
        if(src.find("depthSampler") != std::string::npos) has_depth_sampler = true;
        if(src.find("v_lightCoord") != std::string::npos) has_light_coord = true;
    }
    return has_depth_sampler && has_light_coord;
}

static float uniform_scalar(const ZProgram &p, const char *name, float fallback)
{
    for(const ZUniform &u : p.uniforms)
        if(u.name == name && (u.type == GL_FLOAT || u.type == GL_FLOAT_VEC2 ||
                              u.type == GL_FLOAT_VEC3 || u.type == GL_FLOAT_VEC4))
            return u.f[0];
    return fallback;
}

static bool uniform_vec4(const ZProgram &p, const char *name, float out[4])
{
    for(const ZUniform &u : p.uniforms)
        if(u.name == name && u.type == GL_FLOAT_VEC4)
        {
            out[0] = u.f[0]; out[1] = u.f[1]; out[2] = u.f[2]; out[3] = u.f[3];
            return true;
        }
    return false;
}

static bool uniform_vec2(const ZProgram &p, const char *name, float out[2])
{
    for(const ZUniform &u : p.uniforms)
        if(u.name == name && (u.type == GL_FLOAT_VEC2 || u.type == GL_FLOAT_VEC3 ||
                              u.type == GL_FLOAT_VEC4))
        {
            out[0] = u.f[0]; out[1] = u.f[1];
            return true;
        }
    return false;
}

static bool uniform_vec3(const ZProgram &p, const char *name, float out[3])
{
    for(const ZUniform &u : p.uniforms)
        if(u.name == name && (u.type == GL_FLOAT_VEC3 || u.type == GL_FLOAT_VEC4))
        {
            out[0] = u.f[0]; out[1] = u.f[1]; out[2] = u.f[2];
            return true;
        }
    return false;
}

static bool program_blur9(const ZProgram &p)
{
    if(p.blur9 >= 0) return p.blur9 != 0;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end() || it->second.type != GL_FRAGMENT_SHADER) continue;
        const std::string &src = it->second.source;
        if(src.find("blurSize") != std::string::npos &&
           src.find("4.0 * blurSize") != std::string::npos &&
           src.find("sum - subtract") != std::string::npos) return true;
    }
    return false;
}

static bool vertex_source_has(const ZProgram &p, const char *needle)
{
    /* ?????? draw ???????(6 ???? � ????),??????
     * ????(??, ???, ??????)??,attach ????????? */
    struct Key { const ZProgram *p; std::string needle; std::size_t n; };
    struct Less { bool operator()(const Key &a, const Key &b) const
    {
        if(a.p != b.p) return a.p < b.p;
        if(a.needle != b.needle) return a.needle < b.needle;
        return a.n < b.n;
    } };
    static std::map<Key, bool, Less> memo2;
    Key k{&p, needle, p.shaders.size()};
    auto hit = memo2.find(k);
    if(hit != memo2.end()) return hit->second;
    bool r = false;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end() || it->second.type != GL_VERTEX_SHADER) continue;
        if(it->second.source.find(needle) != std::string::npos) { r = true; break; }
    }
    memo2[k] = r;
    return r;
}

/* 片元着色器只是"把顶点色写出去"（gl_FragColor = v_color）的程序：它的颜色完全来自
 * 顶点，采样贴图那条路径（draw_textured）只用 tint，会把顶点色整片丢掉。
 * electricflower 的花瓣就是这种：1400 层颜色靠 tc 混合，丢了以后每片都变成同一种
 * 亮色，叠加后整屏糊成一片纯黄。 */
static bool frag_vertex_color_only(const ZProgram &p)
{
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end() || it->second.type != GL_FRAGMENT_SHADER) continue;
        const std::string &src = it->second.source;
        if(src.find("sampler2D") != std::string::npos ||
           src.find("samplerCube") != std::string::npos) continue;
        std::size_t pos = src.find("gl_FragColor");
        while(pos != std::string::npos)
        {
            std::size_t end = src.find(';', pos);
            if(end == std::string::npos) break;
            std::string expr = src.substr(pos, end - pos);
            if(expr.find("v_color") != std::string::npos &&
               expr.find("vec4(") == std::string::npos) return true;
            pos = src.find("gl_FragColor", end);
        }
    }
    return false;
}

/* ???????:?? draw ? find_mat4 ??????? � ?? uniform ???,
 * ?? 600 draw ????????????????? pre ???????????
 * ??????,????,uniforms ????(?? uniform)?????? */
static std::map<std::pair<const ZProgram *, std::string>, std::pair<const float *, std::size_t> > g_umat_memo;
static const float *uniform_matrix(const ZProgram &p, const char *name)
{
    std::pair<const ZProgram *, std::string> key(&p, name);
    auto hit = g_umat_memo.find(key);
    if(hit != g_umat_memo.end() && hit->second.second == p.uniforms.size())
        return hit->second.first;
    const float *found = nullptr;
    for(const ZUniform &u : p.uniforms)
        if(u.name == name && u.type == GL_FLOAT_MAT4) { found = u.m; break; }
    g_umat_memo[key] = std::make_pair(found, p.uniforms.size());
    return found;
}

static const float *find_mat2(const ZProgram &p, std::initializer_list<const char*> names)
{
    for(const char* name : names)
        for(const ZUniform &u : p.uniforms)
            if(u.name == name && u.type == GL_FLOAT_MAT2) return u.m;
    return nullptr;
}

static const float *find_mat4(const ZProgram &p, std::initializer_list<const char*> names)
{
    for(const char* name : names)
    {
        const float* m = uniform_matrix(p, name);
        if(m) return m;
    }
    return nullptr;
}

/* 鍒椾富搴?4x4锛歰ut = a * b锛堝拰 WebGL 鐨?mat4 涔樻硶鏂瑰悜涓€鑷达級銆?*/
static void mat4_mul(float out[16], const float a[16], const float b[16])
{
    for(int c = 0; c < 4; ++c)
        for(int r = 0; r < 4; ++r)
        {
            float v = 0.0f;
            for(int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}

/* ZCat 鏃╂湡鐨勭害瀹氬彧璁?mvp/matrix锛屽鑷?tdl 鐨?worldViewProjection銆?
 * 鑰佹暀绋嬬殑 uPMatrix+uMVMatrix 閮介€€鍖栨垚鍗曚綅闃碉細椤剁偣琚綋鎴愯鍓潗鏍囷紝
 * 涓夎褰㈣鐩栨暣灞忥紝鏃㈡參鍙堝畬鍏ㄧ敾閿欍€傝繖閲屾寜甯歌鍛藉悕瑙ｆ瀽鍑虹湡姝ｇ殑 MVP銆?*/
static const float *resolve_mvp(const ZProgram &p, float combined[16])
{
    /* Aquarium 鐨勯奔鍦ㄩ《鐐圭潃鑹插櫒閲岃嚜宸辨瀯閫?world锛?
     *   vz = normalize(worldPosition - nextPosition)
     *   vx = normalize(cross(up, vz)); vy = cross(vz, vx)
     *   world = orientMat * scaleMat
     * 杩欑被绋嬪簭娌℃湁 world uniform锛屽彧鎸?viewProjection 浼氶€€鍖栦负鍗曚綅闃碉紝
     * 楸间細琚敾鍦ㄥ師鐐瑰苟鏀惧ぇ鍒版暣灞忋€傝繖閲屽湪 CPU 渚ч噸寤哄悓涓€涓?world銆?*/
    if(vertex_source_has(p, "nextPosition") && vertex_source_has(p, "worldPosition"))
    {
        const float* vp = find_mat4(p, {"viewProjection", "u_viewProjection",
                                        "viewProjectionMatrix", "u_viewProjectionMatrix"});
        float pos[3], nxt[3];
        if(vp && uniform_vec3(p, "worldPosition", pos) && uniform_vec3(p, "nextPosition", nxt))
        {
            float vz[3] = {pos[0] - nxt[0], pos[1] - nxt[1], pos[2] - nxt[2]};
            float lz = std::sqrt(vz[0]*vz[0] + vz[1]*vz[1] + vz[2]*vz[2]);
            if(lz < 1e-6f) { vz[0] = 0; vz[1] = 0; vz[2] = 1; lz = 1; }
            vz[0] /= lz; vz[1] /= lz; vz[2] /= lz;
            float vx[3] = {vz[2], 0.0f, -vz[0]};
            float lx = std::sqrt(vx[0]*vx[0] + vx[2]*vx[2]);
            if(lx < 1e-6f) { vx[0] = 1; vx[1] = 0; vx[2] = 0; lx = 1; }
            vx[0] /= lx; vx[1] /= lx; vx[2] /= lx;
            float vy[3] = {vz[1]*vx[2] - vz[2]*vx[1],
                           vz[2]*vx[0] - vz[0]*vx[2],
                           vz[0]*vx[1] - vz[1]*vx[0]};
            float sc = uniform_scalar(p, "scale", 1.0f);
            if(std::getenv("ZCAT_DEBUG_FISH"))
            {
                static int s_fish_logs = 0;
                if(s_fish_logs++ < 12)
                    std::fprintf(stderr, "[zcat-fish] pos=(%.2f,%.2f,%.2f) nxt=(%.2f,%.2f,%.2f) scale=%.3f\n",
                                 pos[0], pos[1], pos[2], nxt[0], nxt[1], nxt[2], sc);
            }
            float world[16] = {0};
            world[0] = vx[0]*sc; world[1] = vx[1]*sc; world[2] = vx[2]*sc;
            world[4] = vy[0]*sc; world[5] = vy[1]*sc; world[6] = vy[2]*sc;
            world[8] = vz[0]*sc; world[9] = vz[1]*sc; world[10] = vz[2]*sc;
            world[12] = pos[0]; world[13] = pos[1]; world[14] = pos[2]; world[15] = 1.0f;
            mat4_mul(combined, vp, world);
            return combined;
        }
    }

    const float* direct = find_mat4(p, {"mvp", "matrix", "u_mvp", "uMatrix",
                                       "worldViewProjection", "u_worldViewProjection",
                                       "u_worldviewproj", "worldviewproj",
                                       "modelViewProjection", "u_modelViewProjection",
                                       "mvpMatrix", "transform", "u_transform"});
    if(direct) return direct;

    /* tdl / aquarium 杩欑被绀轰緥鎶婄浉鏈虹煩闃靛拰鐗╀綋鐭╅樀鍒嗗紑浼狅細
     * uniform mat4 viewProjection; uniform mat4 world;
     * gl_Position = viewProjection * world * position;
     * 鍙彇 viewProjection 浼氳鎵€鏈夋ā鍨嬪爢鍦ㄥ師鐐广€?*/
    const float* vp = find_mat4(p, {"viewProjection", "u_viewProjection",
                                    "viewProjectionMatrix", "u_viewProjectionMatrix"});
    const float* world = find_mat4(p, {"world", "u_world", "model", "u_model",
                                       "modelMatrix", "u_modelMatrix", "worldMatrix",
                                       "u_worldMatrix"});
    if(vp && world)
    {
        mat4_mul(combined, vp, world);
        if(std::getenv("ZCAT_DEBUG_MVP2"))
        {
            static int s_m2 = 0;
            if(s_m2++ < 4)
                std::fprintf(stderr, "[mvp2] prog=%u vp=%.2f,%.2f,%.2f,%.2f / %.2f,%.2f,%.2f,%.2f / %.2f,%.2f,%.2f,%.2f / %.2f,%.2f,%.2f,%.2f\n",
                             g_ctx.current_program,
                             (double) vp[0], (double) vp[1], (double) vp[2], (double) vp[3],
                             (double) vp[4], (double) vp[5], (double) vp[6], (double) vp[7],
                             (double) vp[8], (double) vp[9], (double) vp[10], (double) vp[11],
                             (double) vp[12], (double) vp[13], (double) vp[14], (double) vp[15]);
        }
        return combined;
    }

    const float* proj = find_mat4(p, {"uPMatrix", "projection", "u_projection",
                                     "pMatrix", "projMatrix", "u_projMatrix"});
    const float* mv = find_mat4(p, {"uMVMatrix", "modelView", "modelview", "u_modelView",
                                   "mvMatrix", "u_mvMatrix", "view", "u_view",
                                   /* projection + model 杩欑"鐩告満涓庣墿浣撳垎寮€浼?鐨勫啓娉?
                                    * 锛?d-test 灏辨槸 projection/model锛夛紝浠ュ墠娌¤鍑烘潵锛?
                                    * 鎵€鏈?draw 閮介€€鍥炲崟浣嶉樀鍫嗗湪鍘熺偣銆?*/
                                   "model", "u_model", "modelMatrix", "u_modelMatrix"});
    if(proj && mv)
    {
        mat4_mul(combined, proj, mv);
        return combined;
    }

    /* 娌℃湁鍙瘑鍒殑鍚嶅瓧鏃讹紝鍙湁涓€涓?mat4 uniform 灏卞綋鎴?MVP銆?*/
    const float* only = nullptr;
    int mat4_count = 0;
    for(const ZUniform &u : p.uniforms)
        if(u.type == GL_FLOAT_MAT4 && u.name.find("Inverse") == std::string::npos)
        {
            ++mat4_count;
            if(!only) only = u.m;
        }
    return mat4_count == 1 ? only : nullptr;
}

/* 鏉╂垳鎶€ GPU 閻ㄥ嫰鈧劙銆婇悙鍦仯閸忓绨惈鈧懝璇х窗App6 閻ㄥ嫭膩閸ㄥ銆婇悙瑙勬儭鐢?position + normal閿? * 妞ゅ墎鍋ｉ惈鈧懝鎻掓珤閻?mm 閸欐ɑ宕插▔鏇犲殠楠炶埖瀵滈崶鍝勭暰閻愮懓鍘滃┃鎰吀缁?ambient/diffuse/specular閵? * 鏉╂瑩鍣烽崷?2D 婵夘偄鍘栭弮鑸靛瘻闁繗顫嬪锝団€橀弶鍐櫢閹绘帒鈧棿绗佹稉顏堛€婇悙鍦畱閸忓宸遍妴?*/
static float program_uv_scale(const ZProgram &p)
{
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it == g_ctx.shaders.end()) continue;
        if(it->second.source.find("modelUV*8") != std::string::npos ||
           it->second.source.find("modelUV * 8") != std::string::npos) return 8.0f;
    }
    return 1.0f;
}

static void draw_lit(const ZProgram &p, const float model[3][3],
                     const float clip[3][4], const float normal[3][3],
                     const float colors_front[3][3], const float colors_back[3][3],
                     Target &t, const ZTexture *tex = nullptr,
                     const float uv[3][2] = nullptr, float uv_scale = 1.0f,
                     float alpha = 255.0f, const float shadow_lc[3][4] = nullptr,
                     const ZTexture *shadow_tex = nullptr)
{
    ProfAcc pa(g_prof_lit_ms);
    /* 统计实际写入的像素数（ZCAT_COUNT_PX），用来算光栅重绘率 */
    static const bool s_count_px = std::getenv("ZCAT_COUNT_PX") != nullptr;
    /* 分段开关（ZCAT_LIT_STAGE）：1=只算覆盖 2=加深度测试 3=完整着色（默认） */
    static const int s_stage = [](void) -> int {
        const char *e = std::getenv("ZCAT_LIT_STAGE");
        return e ? std::atoi(e) : 3;
    }();
    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    float x[3], y[3], z[3], invw[3];
    for(int i = 0; i < 3; ++i)
    {
        if(clip[i][3] < 1e-5f) return;
        float nx, ny;
        zdog_ndc(clip[i], nx, ny);
        x[i] = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
        y[i] = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
        z[i] = clip[i][2] / clip[i][3];
        invw[i] = 1.0f / clip[i][3];
    }
    int minx = std::max(0, (int) std::floor(std::min(x[0], std::min(x[1], x[2]))));
    int maxx = std::min(t.width - 1, (int) std::ceil(std::max(x[0], std::max(x[1], x[2]))));
    int miny = std::max(0, (int) std::floor(std::min(y[0], std::min(y[1], y[2]))));
    int maxy = std::min(t.height - 1, (int) std::ceil(std::max(y[0], std::max(y[1], y[2]))));
    if(minx > maxx || miny > maxy) return;
    if(prof2_on()) g_prof_box_px += (long long) (maxx - minx + 1) * (long long) (maxy - miny + 1);
    static const bool s_dbg_bbox = std::getenv("ZCAT_DEBUG_BBOX") != nullptr;
    if(s_dbg_bbox)
    {
        static int s_bbox_logs = 0;
        if(s_bbox_logs < 12)
        {
            ++s_bbox_logs;
            std::fprintf(stderr, "[zcat-bbox] (%d,%d)-(%d,%d) area=%d clipz=%.2f,%.2f,%.2f\n",
                         minx, miny, maxx, maxy, (maxx - minx + 1) * (maxy - miny + 1),
                         clip[0][3], clip[1][3], clip[2][3]);
        }
    }
    float d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
    if(std::fabs(d) < 1e-6f) return;
    /* 分段计时开关：只做三角装配、不跑像素循环，用来把 lit 时间里的
     * "每三角固定开销"和"填充开销"分开。 */
    static const bool s_no_shade = std::getenv("ZCAT_NO_SHADE") != nullptr;
    if(s_no_shade) return;
    /* 只做三角装配与分段、不进像素循环（ZCAT_LIT_PREONLY）：用来判断
     * 装配侧到底还有多少固定成本，避免优化到空处 */
    static const bool s_pre_only = std::getenv("ZCAT_LIT_PREONLY") != nullptr;
    bool front = d < 0.0f;
    if(g_ctx.front_face == GL_CW) front = !front;
    bool flat = flat_mode();
    float flat_lit[3] = {1.0f, 1.0f, 1.0f};
    if(flat)
    {
        const float (*c0)[3] = front ? colors_front : colors_back;
        unsigned char q[3];
        if(zdog_mode())
            zdog_lit_color(c0, q);
        else
            flat_rgb((c0[0][0] + c0[1][0] + c0[2][0]) / 3.0f * 255.0f,
                     (c0[0][1] + c0[1][1] + c0[2][1]) / 3.0f * 255.0f,
                     (c0[0][2] + c0[1][2] + c0[2][2]) / 3.0f * 255.0f, q);
        flat_lit[0] = (float) q[0] / 255.0f;
        flat_lit[1] = (float) q[1] / 255.0f;
        flat_lit[2] = (float) q[2] / 255.0f;
    }
    /* 这个探针原来写在像素内环里直接 getenv：等于每片元扫一遍环境块。1M 像素的
     * 画布每帧要几十万到上百万次 getenv，在 aquarium 这类 fill-rate 页里是实打实的
     * 一块开销。提到循环外只读一次。 */
    static const bool s_dbg_litpix = std::getenv("ZCAT_DEBUG_LITPIX") != nullptr;
    const size_t n = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.lit_depth.size() != n) { g_ctx.lit_depth.assign(n, 0xffffu); g_hiz_dirty = true; }
    /* 这个开关原来每三角调一次 getenv——一帧五万次环境块线性扫描 */
    static const bool dbg_litw = std::getenv("ZCAT_DEBUG_LITWRITE") != nullptr;
    /* 重心坐标原来在像素内环里做两次"除以 d"。ARMv7 的 vdiv 是十几二十个周期，
     * 392k 像素的画布上等于每帧近百万次除法。改成先求 d 的倒数，再沿 x 方向增量
     * 推进，每像素只剩两次加法。 */
    const float inv_d = 1.0f / d;
    const float e0y = y[1] - y[2], e0x = x[2] - x[1];
    const float e1y = y[2] - y[0], e1x = x[0] - x[2];
    const float fx0 = (float) minx + 0.5f, fy0 = (float) miny + 0.5f;
    const float w0_base = (e0y * (fx0 - x[2]) + e0x * (fy0 - y[2])) * inv_d;
    const float w1_base = (e1y * (fx0 - x[2]) + e1x * (fy0 - y[2])) * inv_d;
    const float w0_dx = e0y * inv_d, w0_dy = e0x * inv_d;
    const float w1_dx = e1y * inv_d, w1_dy = e1x * inv_d;
    /* Per-row span: w0, w1, w2 are all affine in screen space, so each
     * "w >= -eps" gives one x bound; intersecting the three bounds yields the
     * exact pixel range this row can write. The old code walked the whole
     * bbox: 8.1M px per aquarium frame against only 0.48M covered pixels,
     * i.e. 94% of loop iterations were wasted on "test failed, continue". */
    const float w2_dx = -(w0_dx + w1_dx);
    /* Depth state is loop invariant: hoist it so the compiler emits a
     * predictable compare instead of an indirect jump per pixel. */
    const bool dt_on = g_ctx.depth_test;
    const bool dmask_on = g_ctx.depth_mask;
    const int df_id = (int) g_ctx.depth_func;
    const bool df_le = (df_id == GL_LESS || df_id == GL_LEQUAL);
    const bool df_never = (df_id == GL_NEVER);
    const bool df_greater = (df_id == GL_GREATER);
    const bool df_gequal = (df_id == GL_GEQUAL);
    const bool df_notequal = (df_id == GL_NOTEQUAL);
    const bool df_equal = (df_id == GL_EQUAL);
    /* Nearest depth of this triangle: z is linear in screen space, so the
     * minimum sits on a vertex. Used by the 8x8 tile early-out below. */
    unsigned short dmin_z = 0xffffu;
    for(int vi = 0; vi < 3; ++vi)
    {
        float zc = std::max(0.0f, std::min(65535.0f, (z[vi] * 0.5f + 0.5f) * 65535.0f));
        unsigned short dv = (unsigned short) zc;
        if(dv < dmin_z) dmin_z = dv;
    }    /* 边界余量取 0：任何非零余量都会在 |w_dx| 很小的"近乎水平的那条边"上
     * 被放大成 -eps/w_dx 个像素（细碎三角的 w_dx 常小到 1e-4，0.001 的余量
     * 就是十几像素的假宽度），迭代量立刻翻三倍。按精确交点取整即可。 */
        if(s_hiz_on)
    {
        if(g_hiz_w != t.width || g_hiz_h != t.height)
        {
            g_hiz_w = t.width; g_hiz_h = t.height;
            g_hiz_tw = (t.width + 7) / 8; g_hiz_th = (t.height + 7) / 8;
            ZHiZ z0; z0.mn = 0xffffu; z0.mx = 0xffffu; z0.n = 0;
            g_hiz.assign((size_t) g_hiz_tw * (size_t) g_hiz_th, z0);
            g_hiz_dirty = false;
        }
        if(g_hiz_dirty)
        {
            for(size_t i = 0; i < g_hiz.size(); ++i){ g_hiz[i].mn = 0xffffu; g_hiz[i].mx = 0xffffu; g_hiz[i].n = 0; }
            g_hiz_dirty = false;
        }
    }
    const bool hiz_use = s_hiz_on && dt_on && dmask_on && df_le;
    size_t lit_written = 0, lit_rejected = 0;
    const float span_eps = 0.0f;
    /* ???????? draw ???:???????? alpha ??????????
     * ??????? store_pixel(???)?????,????????????? */
    const bool sol_ok = !g_ctx.blend ||
        (g_ctx.blend_src == GL_SRC_ALPHA && g_ctx.blend_dst == GL_ONE_MINUS_SRC_ALPHA);
    const unsigned char a8 = to8(alpha);
    const unsigned char aout = g_ctx.blend ? (unsigned char) 255 : a8;
    if(s_pre_only) return;
    for(int py = miny; py <= maxy; ++py)
    {
        const float row = (float) (py - miny);
        float w0 = w0_base + w0_dy * row;
        float w1 = w1_base + w1_dy * row;
        float lo = (float) minx, hi = (float) maxx;
        if(w0_dx > 1e-9f) { float t = (float) minx + (-span_eps - w0) / w0_dx; if(t > lo) lo = t; }
        else if(w0_dx < -1e-9f) { float t = (float) minx + (-span_eps - w0) / w0_dx; if(t < hi) hi = t; }
        else if(w0 < -span_eps) continue;
        if(w1_dx > 1e-9f) { float t = (float) minx + (-span_eps - w1) / w1_dx; if(t > lo) lo = t; }
        else if(w1_dx < -1e-9f) { float t = (float) minx + (-span_eps - w1) / w1_dx; if(t < hi) hi = t; }
        else if(w1 < -span_eps) continue;
        float w2r = 1.0f - w0 - w1;
        if(w2_dx > 1e-9f) { float t = (float) minx + (-span_eps - w2r) / w2_dx; if(t > lo) lo = t; }
        else if(w2_dx < -1e-9f) { float t = (float) minx + (-span_eps - w2r) / w2_dx; if(t < hi) hi = t; }
        else if(w2r < -span_eps) continue;
        /* w 在像素中心上取值（w0_base 就取在 minx+0.5 处），所以算出来的
         * lo/hi 已经是"像素索引"量纲，直接 ceil/floor 就是精确段；任何额外
         * 的 ±0.5 或 ±eps 都会把段整体挪开、漏掉边界像素（blob 会出一片
         * 点状漏点）。 */
        int xa = (int) std::ceil(lo);
        int xb = (int) std::floor(hi);
        if(xa < minx) xa = minx;
        if(xb > maxx) xb = maxx;
        if(xa > xb) continue;
        if(prof2_on()) g_prof_iter_px += (long long) (xb - xa + 1);
        w0 += w0_dx * (float) (xa - minx);
        w1 += w1_dx * (float) (xa - minx);
        int sx = xa;
        while(sx <= xb)
        {
            int se = (sx & ~7) + 8;
            if(se > xb + 1) se = xb + 1;
            if(hiz_use)
            {
                ZHiZ &ht1 = g_hiz[(size_t) (py >> 3) * (size_t) g_hiz_tw + (size_t) (sx >> 3)];
                if(ht1.n >= 64 && (unsigned) dmin_z > (unsigned) ht1.mx + 1u)
                {
                    int adv = se - sx;
                    w0 += w0_dx * (float) adv;
                    w1 += w1_dx * (float) adv;
                    sx = se;
                    continue;
                }
            }
            const size_t db = (size_t) py * (size_t) t.width;
            unsigned short *drow = &g_ctx.lit_depth[0] + db;
            const float zz0 = z[0] * w0 + z[1] * w1 + z[2] * (1.0f - w0 - w1);
            const float zdx = z[0] * w0_dx + z[1] * w1_dx - z[2] * (w0_dx + w1_dx);
            float zz = zz0;
            for(int px = sx; px < se; ++px, w0 += w0_dx, w1 += w1_dx, zz += zdx)
            {
                const float w2 = 1.0f - w0 - w1;
                if(w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;
                const float zn = zz * 0.5f + 0.5f;
                const unsigned short depth = (unsigned short)
                    (zn <= 0.0f ? 0u : (zn >= 1.0f ? 65535u : zn * 65535.0f));
                const size_t di = db + (size_t) px;
                if(dt_on)
                {
                    const unsigned short old = drow[px];
                    bool pass;
                    if(df_le) pass = depth <= old + 1;
                    else if(df_never) pass = false;
                    else if(df_greater) pass = depth > old;
                    else if(df_gequal) pass = depth >= old;
                    else if(df_notequal) pass = depth != old;
                    else if(df_equal) pass = (depth > old ? depth - old : old - depth) <= 1;
                    else pass = true;
                    if(!pass) continue;
                    if(dmask_on) drow[px] = depth;
                }
            if(s_count_px) ++g_prof_pixels;
            if(s_stage <= 1) continue;
            float pw0 = w0 * invw[0], pw1 = w1 * invw[1], pw2 = w2 * invw[2];
            float sum = pw0 + pw1 + pw2;
            if(std::fabs(sum) < 1e-9f) continue;
            /* 同一次倒数：原来这三次 /= 是每片元又多 3 次除法。 */
            float inv_sum = rcp_fast(sum);
            pw0 *= inv_sum; pw1 *= inv_sum; pw2 *= inv_sum;
            const float (*c)[3] = front ? colors_front : colors_back;
            float r = c[0][0] * pw0 + c[1][0] * pw1 + c[2][0] * pw2;
            float gg = c[0][1] * pw0 + c[1][1] * pw1 + c[2][1] * pw2;
            float b = c[0][2] * pw0 + c[1][2] * pw1 + c[2][2] * pw2;
            if(tex && uv)
            {
                float u = (uv[0][0] * pw0 + uv[1][0] * pw1 + uv[2][0] * pw2) * uv_scale;
                float v = (uv[0][1] * pw0 + uv[1][1] * pw1 + uv[2][1] * pw2) * uv_scale;
                unsigned char tc[4];
                sample_texture(*tex, u, v, tc);
                r *= (float) tc[0] / 255.0f;
                gg *= (float) tc[1] / 255.0f;
                b *= (float) tc[2] / 255.0f;
            }
            if(flat)
            {
                r = flat_lit[0];
                gg = flat_lit[1];
                b = flat_lit[2];
            }
            /* columns 的阴影读取：逐像素解包阴影贴图并与 v_lightCoord 比较，硬阴影按环境项兜底 */
            if(shadow_lc && shadow_tex && shadow_tex->width > 0)
            {
                float lcx = shadow_lc[0][0] * pw0 + shadow_lc[1][0] * pw1 + shadow_lc[2][0] * pw2;
                float lcy = shadow_lc[0][1] * pw0 + shadow_lc[1][1] * pw1 + shadow_lc[2][1] * pw2;
                float lcz = shadow_lc[0][2] * pw0 + shadow_lc[1][2] * pw1 + shadow_lc[2][2] * pw2;
                float lcw = shadow_lc[0][3] * pw0 + shadow_lc[1][3] * pw1 + shadow_lc[2][3] * pw2;
                unsigned char sc[4];
                sample_texture(*shadow_tex, lcx * 0.5f + 0.5f, 1.0f - (lcy * 0.5f + 0.5f), sc);
                float sd = ((float) sc[0] / 255.0f) / 1677216.0f + ((float) sc[1] / 255.0f) / 65536.0f +
                           ((float) sc[2] / 255.0f) / 256.0f + (float) sc[3] / 255.0f;
                /* 页面原式 (1-z)/w 与写入侧 0.5*ndc+0.5 不同量纲（正好是 2*(1-packed)），
                 * 照抄会把“更远的遮挡物”判成阴影。这里按标准阴影映射比较同量纲深度。
                 * 优先用引擎自己的 16bit 深度快照（RGBA 打包只有 8bit/通道，噪声大）。 */
                bool no_occluder = (sc[0] == 0 && sc[1] == 0 && sc[2] == 0);
                if(!g_shadow_depth.empty() && g_shadow_depth_w == shadow_tex->width &&
                   g_shadow_depth_h == shadow_tex->height)
                {
                    float u = lcx * 0.5f + 0.5f, v = lcy * 0.5f + 0.5f;
                    if(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f)
                    {
                        sd = shadow_depth_at(u, v);
                        no_occluder = (sd >= 1.0f);
                    }
                    else sd = 1.0f;
                }
                const bool in_lc = (lcx > -1.0f && lcx < 1.0f && lcy > -1.0f && lcy < 1.0f);
                float objd = (std::fabs(lcw) > 1e-9f) ? 0.5f * (lcz / lcw) + 0.5f : 1.0f;
                float sh = (!no_occluder && in_lc && sd + 0.0015f < objd) ? 1.0f : 0.0f;
                float mul = 1.0f - 0.65f * sh;
                r *= mul;
                gg *= mul;
                b *= mul;
            }
            if(s_count_px) ++g_prof_passed;
            if(s_stage <= 2) continue;
            if(s_dbg_litpix && px == t.width / 2 && py == t.height * 3 / 4)
            {
                static std::vector<GLuint> s_lp;
                if(std::find(s_lp.begin(), s_lp.end(), g_ctx.current_program) == s_lp.end())
                {
                    s_lp.push_back(g_ctx.current_program);
                    std::fprintf(stderr,
                        "[litpix] prog=%u px=%d py=%d tex=%dx%d out=%.1f,%.1f,%.1f\n",
                        g_ctx.current_program, px, py, tex ? tex->width : 0, tex ? tex->height : 0,
                        r * 255.0f, gg * 255.0f, b * 255.0f);
                }
            }
            if(sol_ok && a8 == 255)
                t.pixels[di] = t.pack(to8(r * 255.0f), to8(gg * 255.0f), to8(b * 255.0f), aout);
            else
                store_pixel(t, di, r * 255.0f, gg * 255.0f, b * 255.0f, alpha);
            }
            sx = se;
        }
    }
}

/* columns 这类“把深度打包进 RGBA”的阴影写入 pass：
 *   depth = gl_FragCoord.z / gl_FragCoord.w;   gl_FragColor = fract(shift * depth)
 * 引擎按同一公式逐像素算，打包后写进当前绑定的 FBO 颜色图。 */
static void draw_shadow_map(const float clip[3][4], Target &t)
{

    /* Depth state hoisted out of the pixel loop (see draw_lit): a switch on
     * depth_func per pixel is an indirect jump, and it dominated the fill cost. */
    const bool dt_on = g_ctx.depth_test;
    const bool dmask_on = g_ctx.depth_mask;
    const int df_id = (int) g_ctx.depth_func;
    const bool df_le = (df_id == GL_LESS || df_id == GL_LEQUAL);
    const bool df_never = (df_id == GL_NEVER);
    const bool df_greater = (df_id == GL_GREATER);
    const bool df_gequal = (df_id == GL_GEQUAL);
    const bool df_notequal = (df_id == GL_NOTEQUAL);
    const bool df_equal = (df_id == GL_EQUAL);    if(!t.pixels) return;
    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    float x[3], y[3], z[3], w[3];
    for(int i = 0; i < 3; ++i)
    {
        if(clip[i][3] <= 1e-6f) return;
        float nx, ny;
        zdog_ndc(clip[i], nx, ny);
        x[i] = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
        y[i] = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
        z[i] = clip[i][2] / clip[i][3];
        w[i] = clip[i][3];
    }
    int minx = std::max(0, (int) std::floor(std::min(x[0], std::min(x[1], x[2]))));
    int maxx = std::min(t.width - 1, (int) std::ceil(std::max(x[0], std::max(x[1], x[2]))));
    int miny = std::max(0, (int) std::floor(std::min(y[0], std::min(y[1], y[2]))));
    int maxy = std::min(t.height - 1, (int) std::ceil(std::max(y[0], std::max(y[1], y[2]))));
    if(minx > maxx || miny > maxy) return;
    const float d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
    if(std::fabs(d) < 1e-6f) return;
    const size_t n = (size_t) t.width * (size_t) t.height;
    if(g_ctx.lit_depth.size() != n) { g_ctx.lit_depth.assign(n, 0xffffu); g_hiz_dirty = true; }
    /* 阴影 pass 也是全屏级填充，同样把每片元两次除法换成一次倒数 + 增量推进。 */
    const float inv_d2 = 1.0f / d;
    const float s0y = y[1] - y[2], s0x = x[2] - x[1];
    const float s1y = y[2] - y[0], s1x = x[0] - x[2];
    const float sfx0 = (float) minx + 0.5f, sfy0 = (float) miny + 0.5f;
    const float sw0_base = (s0y * (sfx0 - x[2]) + s0x * (sfy0 - y[2])) * inv_d2;
    const float sw1_base = (s1y * (sfx0 - x[2]) + s1x * (sfy0 - y[2])) * inv_d2;
    const float sw0_dx = s0y * inv_d2, sw0_dy = s0x * inv_d2;
    const float sw1_dx = s1y * inv_d2, sw1_dy = s1x * inv_d2;
    for(int py = miny; py <= maxy; ++py)
    {
        const float row = (float) (py - miny);
        float w0 = sw0_base + sw0_dy * row;
        float w1 = sw1_base + sw1_dy * row;
        for(int px = minx; px <= maxx; ++px, w0 += sw0_dx, w1 += sw1_dx)
        {
            float w2 = 1.0f - w0 - w1;
            if(w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;
            float zz = z[0] * w0 + z[1] * w1 + z[2] * w2;
            unsigned short depth = (unsigned short) std::max(0.0f, std::min(65535.0f,
                (zz * 0.5f + 0.5f) * 65535.0f));
            size_t di = (size_t) py * (size_t) t.width + (size_t) px;
            if(dt_on)
                {
                    unsigned short old = g_ctx.lit_depth[di];
                    bool pass;
                    if(df_le) pass = depth <= old + 1;
                    else if(df_never) pass = false;
                    else if(df_greater) pass = depth > old;
                    else if(df_gequal) pass = depth >= old;
                    else if(df_notequal) pass = depth != old;
                    else if(df_equal) pass = (depth > old ? depth - old : old - depth) <= 1;
                    else pass = true;
                    if(!pass) continue;
                    if(dmask_on) { g_ctx.lit_depth[di] = depth; g_hiz_dirty = true; }
                }
            /* gl_FragCoord.z = z_win，gl_FragCoord.w = 1/w_clip，所以两者相除 = z_win*w_clip */
            float wc = w[0] * w0 + w[1] * w1 + w[2] * w2;
            float dd = (zz * 0.5f + 0.5f) * wc;
            const float shift[4] = {16777216.0f, 65536.0f, 256.0f, 1.0f};
            float comp[4];
            for(int k = 0; k < 4; ++k)
            {
                float v = dd * shift[k];
                v -= std::floor(v);      /* fract() */
                comp[k] = std::min(255.0f, std::max(0.0f, v * 255.0f));
            }
            store_pixel(t, di, comp[0], comp[1], comp[2], comp[3]);
        }
    }
}

static void lit_vertex_color(const float mm[16], const float pos[3], const float nrm[3],
                             bool back, float out[3])
{
    float wp[3], wn[3], np[3];
    for(int i = 0; i < 3; ++i)
        wp[i] = mm[i] * pos[0] + mm[4 + i] * pos[1] + mm[8 + i] * pos[2] + mm[12 + i];
    np[0] = pos[0] + nrm[0]; np[1] = pos[1] + nrm[1]; np[2] = pos[2] + nrm[2];
    for(int i = 0; i < 3; ++i)
        wn[i] = (mm[i] * np[0] + mm[4 + i] * np[1] + mm[8 + i] * np[2] + mm[12 + i]) - wp[i];
    float len = std::sqrt(wn[0] * wn[0] + wn[1] * wn[1] + wn[2] * wn[2]);
    if(len > 1e-12f) { wn[0] /= len; wn[1] /= len; wn[2] /= len; }
    if(back) { wn[0] = -wn[0]; wn[1] = -wn[1]; wn[2] = -wn[2]; }
    const float light[3] = {40.0f, 10.0f, 20.0f};
    float vp[3];
    for(int i = 0; i < 3; ++i) vp[i] = light[i] - wp[i];
    float vlen = std::sqrt(vp[0] * vp[0] + vp[1] * vp[1] + vp[2] * vp[2]);
    if(vlen > 1e-12f) { vp[0] /= vlen; vp[1] /= vlen; vp[2] /= vlen; }
    float nd = std::max(0.0f, wn[0] * vp[0] + wn[1] * vp[1] + wn[2] * vp[2]);
    float spec = std::pow(nd, 50.0f);
    float lit = 0.1f + 0.7f * nd + 0.3f * spec;
    lit *= 0.9f;
    out[0] = out[1] = out[2] = lit;
}

static GLuint attrib_for_role(const ZProgram &p, const char *role, GLuint fallback);

/* 精确名字（大小写不敏感）找属性位置：ROYGBIV 的实例化几何同时有 position 和 positionOffset，
 * 而 attrib_for_role("pos") 是"名字里含 pos"的模糊匹配，顺序靠前的 positionOffset 会先中招。 */
static GLuint attrib_exact(const ZProgram &p, const char *name)
{
    const std::vector<ZActiveAttrib> &attribs = active_attribs(p);
    for(const ZActiveAttrib &a : attribs)
    {
        std::string n = a.name;
        for(char &c : n) c = (char) std::tolower((unsigned char) c);
        std::string want = name;
        for(char &c : want) c = (char) std::tolower((unsigned char) c);
        if(n == want) return (GLuint) a.location;
    }
    return 0xFFFFFFFFu;
}

/* 顶点坐标属性：先认精确的 position，没有才退回模糊匹配。 */
static GLuint attrib_position(const ZProgram &p)
{
    GLuint exact = attrib_exact(p, "position");
    if(exact != 0xFFFFFFFFu) return exact;
    return attrib_for_role(p, "pos", 0);
}

static GLuint attrib_for_role(const ZProgram &p, const char *role, GLuint fallback)
{
    const std::vector<ZActiveAttrib> &attribs = active_attribs(p);
    for(const ZActiveAttrib &a : attribs)
    {
        std::string n = a.name;
        for(char &c : n) c = (char) std::tolower((unsigned char) c);
        if(std::strcmp(role, "pos") == 0)
        {
            if(n.find("pos") != std::string::npos || n.find("position") != std::string::npos ||
               n.find("vertex") != std::string::npos) return (GLuint) a.location;
        }
        else if(std::strcmp(role, "uv") == 0)
        {
            if(n.find("uv") != std::string::npos || n.find("texcoord") != std::string::npos ||
               n.find("tex_coord") != std::string::npos || n.find("vtex") != std::string::npos)
                return (GLuint) a.location;
        }
        else if(std::strcmp(role, "color") == 0)
        {
            if(n.find("color") != std::string::npos || n.find("colour") != std::string::npos)
                return (GLuint) a.location;
        }
        else if(std::strcmp(role, "normal") == 0)
        {
            if(n.find("normal") != std::string::npos || n.find("nrm") != std::string::npos)
                return (GLuint) a.location;
        }
    }
    return fallback;
}

/* Zdog 椋庢牸瀹炰綋涓夎褰細姣忎釜闈竴涓浐瀹氱伆搴︼紝涓嶅仛绾圭悊/鎻掑€笺€?*/
static void draw_solid_tri(const float clip[3][4], float r, float g, float b, Target &t)
{

    /* Depth state hoisted out of the pixel loop (see draw_lit): a switch on
     * depth_func per pixel is an indirect jump, and it dominated the fill cost. */
    const bool dt_on = g_ctx.depth_test;
    const bool dmask_on = g_ctx.depth_mask;
    const int df_id = (int) g_ctx.depth_func;
    const bool df_le = (df_id == GL_LESS || df_id == GL_LEQUAL);
    const bool df_never = (df_id == GL_NEVER);
    const bool df_greater = (df_id == GL_GREATER);
    const bool df_gequal = (df_id == GL_GEQUAL);
    const bool df_notequal = (df_id == GL_NOTEQUAL);
    const bool df_equal = (df_id == GL_EQUAL);    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    float x[3], y[3], z[3], invw[3];
    for(int i = 0; i < 3; ++i)
    {
        if(clip[i][3] < 1e-5f) return;
        float nx, ny;
        zdog_ndc(clip[i], nx, ny);
        x[i] = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
        y[i] = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
        z[i] = clip[i][2] / clip[i][3];
        invw[i] = 1.0f / clip[i][3];
    }
    int minx = std::max(0, (int) std::floor(std::min(x[0], std::min(x[1], x[2]))));
    int maxx = std::min(t.width - 1, (int) std::ceil(std::max(x[0], std::max(x[1], x[2]))));
    int miny = std::max(0, (int) std::floor(std::min(y[0], std::min(y[1], y[2]))));
    int maxy = std::min(t.height - 1, (int) std::ceil(std::max(y[0], std::max(y[1], y[2]))));
    if(minx > maxx || miny > maxy) return;
    float d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
    if(std::fabs(d) < 1e-6f) return;
    const size_t n = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.lit_depth.size() != n) { g_ctx.lit_depth.assign(n, 0xffffu); g_hiz_dirty = true; }
    size_t lit_written = 0, lit_rejected = 0;
    /* 这个开关原来每三角调一次 getenv——一帧五万次环境块线性扫描 */
    static const bool dbg_litw = std::getenv("ZCAT_DEBUG_LITWRITE") != nullptr;
    /* 重心坐标原来在像素内环里做两次"除以 d"。ARMv7 的 vdiv 是十几二十个周期，
     * 392k 像素的画布上等于每帧近百万次除法。改成先求 d 的倒数，再沿 x 方向增量
     * 推进，每像素只剩两次加法。 */
    const float inv_d = 1.0f / d;
    const float e0y = y[1] - y[2], e0x = x[2] - x[1];
    const float e1y = y[2] - y[0], e1x = x[0] - x[2];
    const float fx0 = (float) minx + 0.5f, fy0 = (float) miny + 0.5f;
    const float w0_base = (e0y * (fx0 - x[2]) + e0x * (fy0 - y[2])) * inv_d;
    const float w1_base = (e1y * (fx0 - x[2]) + e1x * (fy0 - y[2])) * inv_d;
    const float w0_dx = e0y * inv_d, w0_dy = e0x * inv_d;
    const float w1_dx = e1y * inv_d, w1_dy = e1x * inv_d;
    for(int py = miny; py <= maxy; ++py)
    {
        const float row = (float) (py - miny);
        float w0 = w0_base + w0_dy * row;
        float w1 = w1_base + w1_dy * row;
        for(int px = minx; px <= maxx; ++px, w0 += w0_dx, w1 += w1_dx)
        {
            float w2 = 1.0f - w0 - w1;
            if(w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;
            float zz = z[0] * w0 + z[1] * w1 + z[2] * w2;
            unsigned short depth = (unsigned short) std::max(0.0f, std::min(65535.0f,
                (zz * 0.5f + 0.5f) * 65535.0f));
            size_t di = (size_t) py * (size_t) t.width + (size_t) px;
            if(dt_on)
                {
                    unsigned short old = g_ctx.lit_depth[di];
                    bool pass;
                    if(df_le) pass = depth <= old + 1;
                    else if(df_never) pass = false;
                    else if(df_greater) pass = depth > old;
                    else if(df_gequal) pass = depth >= old;
                    else if(df_notequal) pass = depth != old;
                    else if(df_equal) pass = (depth > old ? depth - old : old - depth) <= 1;
                    else pass = true;
                    if(!pass) continue;
                    if(dmask_on) { g_ctx.lit_depth[di] = depth; g_hiz_dirty = true; }
                }
            store_pixel(t, di, r, g, b, 255.0f);
        }
    }
}

static bool is_fish_program(const ZProgram &p)
{
    bool pos = false, nxt = false, scl = false;
    for(const ZUniform &u : p.uniforms)
    {
        if(u.name == "worldPosition") pos = true;
        else if(u.name == "nextPosition") nxt = true;
        else if(u.name == "scale") scl = true;
    }
    return pos && nxt && scl;
}

/* 鎶?Aquarium 鐨勯奔缃戞牸鏇挎崲鎴?Zdog 鍩烘湰浣撶粍鍚堬細
 * 韬共鍦嗘煴 + 澶撮儴鍦嗛敟 + 灏鹃儴鏀剁粏鍦嗛敟 + 涓ょ墖涓夎灏鹃硩銆?
 * 鎸夋瘡鏉＄殑 seed 鍒?5 涓綋鍨嬫。锛屽苟缁欐瘡妗ｄ竴缁勫钩娑傝壊锛屾帴杩戝師鍦烘櫙閲屽皬楸?涓奔/澶ч奔鐨勫樊鍒€?*/
static void zdog_draw_fish(const float m[16], Target &t, unsigned int seed)
{
    const int SEG = 8;
    /* 浣撳瀷妗ｏ細0 灏忛摱楸笺€? 涓摑楸笺€? 缁嗛暱涓奔銆? 澶ч摱楸笺€? 澶ц楸笺€?*/
    int type = (int) (seed % 5u);
    float R = 0.26f, L = 1.0f, finH = 0.40f;
    float cr = 170.0f, cg = 186.0f, cb = 190.0f;
    switch(type)
    {
        case 0: R = 0.19f; L = 0.86f; finH = 0.38f; cr = 196; cg = 208; cb = 208; break;
        case 1: R = 0.31f; L = 1.00f; finH = 0.42f; cr =  92; cg = 150; cb = 188; break;
        case 2: R = 0.27f; L = 1.12f; finH = 0.34f; cr =  62; cg = 116; cb = 152; break;
        case 3: R = 0.44f; L = 1.02f; finH = 0.52f; cr = 158; cg = 160; cb = 152; break;
        default:R = 0.38f; L = 1.16f; finH = 0.48f; cr = 166; cg = 140; cb = 112; break;
    }
    /* 鍚屽瀷鍐呴儴鍐嶅仛涓€鐐瑰帤搴﹀拰鏄庡害鎵板姩锛岄伩鍏嶄竴鎵归奔鍍忓鍒剁矘璐淬€?*/
    float wob = 1.0f + (float) ((seed >> 4) % 5u) * 0.04f - 0.08f;
    R *= wob;
    float shade = 1.0f + (float) ((seed >> 8) % 5u) * 0.04f - 0.08f;
    cr *= shade; cg *= shade; cb *= shade;

    auto emit = [&](const float a[3], const float b[3], const float c[3],
                    float r, float g, float bl)
    {
        float clip[3][4];
        const float *vs[3] = {a, b, c};
        for(int i = 0; i < 3; ++i)
        {
            const float *v = vs[i];
            clip[i][0] = m[0]*v[0] + m[4]*v[1] + m[8]*v[2] + m[12];
            clip[i][1] = m[1]*v[0] + m[5]*v[1] + m[9]*v[2] + m[13];
            clip[i][2] = m[2]*v[0] + m[6]*v[1] + m[10]*v[2] + m[14];
            clip[i][3] = m[3]*v[0] + m[7]*v[1] + m[11]*v[2] + m[15];
        }
        draw_solid_tri(clip, r, g, bl, t);
    };
    auto part = [&](const float a[3], const float b[3], const float c[3], float k)
    {
        emit(a, b, c, cr * k, cg * k, cb * k);
    };

    auto ring = [&](float z, float rad, float out[SEG][3])
    {
        for(int i = 0; i < SEG; ++i)
        {
            float a = (float) i * 6.2831853f / (float) SEG;
            out[i][0] = std::cos(a) * rad;
            out[i][1] = std::sin(a) * rad;
            out[i][2] = z;
        }
    };

    float bodyA[SEG][3], bodyB[SEG][3], tailB[SEG][3];
    ring(-0.34f * L, R, bodyA);            /* 韬共鍚庣 */
    ring( 0.26f * L, R, bodyB);            /* 韬共鍓嶇 */
    ring(-0.66f * L, R * 0.30f, tailB);    /* 灏剧鏀剁粏 */

    /* 韬共鍦嗘煴锛氳儗渚х暐浜€佽吂渚х暐鏆楋紝杩滅湅浠嶆湁浣撶Н銆?*/
    for(int i = 0; i < SEG; ++i)
    {
        int j = (i + 1) % SEG;
        float k = (i % SEG) < SEG / 2 ? 1.03f : 0.92f;
        part(bodyA[i], bodyB[i], bodyB[j], k);
        part(bodyA[i], bodyB[j], bodyA[j], k);
    }
    /* 澶?韬€佽韩/灏剧洿鎺ヤ互澶ц壊鍧楁嫾鎺ワ紝涓嶅啀鐢绘帴缂濈粏鑺傘€?*/
    /* 澶撮儴鍦嗛敟锛氳函骞插墠绔敹鎴愬皷鍢?*/
    float nose[3] = {0, 0, 0.82f * L};
    for(int i = 0; i < SEG; ++i)
    {
        int j = (i + 1) % SEG;
        emit(bodyB[i], nose, bodyB[j], cr * 1.14f, cg * 1.12f, cb * 1.10f);
    }
    /* 灏鹃儴鍦嗛敟 */
    for(int i = 0; i < SEG; ++i)
    {
        int j = (i + 1) % SEG;
        part(bodyA[i], tailB[i], tailB[j], 0.84f);
        part(bodyA[i], tailB[j], bodyA[j], 0.84f);
    }
    /* 灏鹃硩锛氫袱鐗囦笁瑙掑舰锛屾部 X=0 骞抽潰涓婁笅灞曞紑 */
    float finBase[3] = {0, 0, -0.62f * L};
    float finTop[3]  = {0,  finH, -1.02f * L};
    float finBot[3]  = {0, -finH, -1.02f * L};
    float finMid[3]  = {0, 0, -0.98f * L};
    part(finBase, finTop, finMid, 0.70f);
    part(finBase, finMid, finBot, 0.70f);
    /* 鑳岄硩锛氫竴灏忕墖绔嬭捣鏉ョ殑涓夎锛屼腑楸?澶ч奔鏇存槑鏄俱€?*/
    if(type != 0)
    {
        float dfA[3] = {0, R * 0.95f, -0.10f * L};
        float dfB[3] = {0, R * 0.95f, 0.20f * L};
        float dfC[3] = {0, R * 1.85f, -0.02f * L};
        emit(dfA, dfB, dfC, cr * 0.78f, cg * 0.78f, cb * 0.78f);
    }
    /* Zdog 鐨勭溂鐫涳細澶翠晶涓€鏋氭繁鐏拌彵褰紝璁╁壀褰变竴鐪艰兘璇绘垚楸笺€?*/
    for(int side = -1; side <= 1; side += 2)
    {
        float ex = R * 1.02f * (float) side;
        float ec[3] = {ex, 0.0f, 0.16f * L};
        float up[3] = {ex, R * 0.19f, 0.16f * L};
        float dn[3] = {ex, -R * 0.19f, 0.16f * L};
        float fw[3] = {ex, 0.0f, 0.26f * L};
        float bw[3] = {ex, 0.0f, 0.08f * L};
        emit(ec, up, fw, 40.0f, 44.0f, 48.0f);
        emit(ec, fw, dn, 40.0f, 44.0f, 48.0f);
        emit(ec, dn, bw, 40.0f, 44.0f, 48.0f);
        emit(ec, bw, up, 40.0f, 44.0f, 48.0f);
    }
}

struct ZdogPt
{
    float x, y, z;
};

struct ZdogTri
{
    ZdogPt p[3];
    ZdogPt o[3];           /* 鍚屼竴椤剁偣鐨勭墿浣撶┖闂村潗鏍囷細褰㈢姸鏃忓垽瀹氳鐢紝灞忓箷鍧愭爣鍒や笉鍑烘柟/鍦?閿?*/
    float cx, cy, cz;
    float cw;
    float uv[3][2];
    bool has_uv;
    unsigned char tc[3];   /* 閫愪笁瑙掑舰鍙栨牱寰楀埌鐨勫簳鑹?*/
    bool live;             /* 鍏ㄩ€忔槑涓夎褰笉鐢?*/
};

/* 鍗曚釜绾圭悊閲囨牱锛歎V 鍙栧皬鏁伴儴鍒嗭紙atlased 璐村浘甯哥敤 wrap 琛ㄧず锛夛紝杩斿洖棰滆壊涓?alpha銆?*/
static bool zdog_texel(const ZTexture &tex, float uu, float vv, unsigned char out[3],
                       unsigned char &alpha)
{
    if(tex.width <= 0 || tex.height <= 0 || tex.data.empty()) return false;
    uu -= std::floor(uu);
    vv -= std::floor(vv);
    int sx = (int) (uu * (float) (tex.width - 1));
    int sy = (int) ((1.0f - vv) * (float) (tex.height - 1));
    sx = std::max(0, std::min(tex.width - 1, sx));
    sy = std::max(0, std::min(tex.height - 1, sy));
    size_t at = ((size_t) sy * (size_t) tex.width + (size_t) sx) * 4;
    if(at + 3 >= tex.data.size()) return false;
    out[0] = tex.data[at];
    out[1] = tex.data[at + 1];
    out[2] = tex.data[at + 2];
    alpha = tex.data[at + 3];
    return true;
}

static bool zdog_pt_less(const ZdogPt &a, const ZdogPt &b)
{
    return a.x < b.x || (a.x == b.x && a.y < b.y);
}

static float zdog_cross(const ZdogPt &o, const ZdogPt &a, const ZdogPt &b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

/* 涓€涓?draw 鐨勬墍鏈夐《鐐规姇褰卞悗鍙栧嚫鍖咃紝浣滀负涓€涓ぇ鑹插潡濉厖銆?
 * 杩欐槸 Zdog 鍚庣鐨勫熀鏈搷浣滐細24k 涓夎褰?-> 姣?draw 涓€涓?2D 澶氳竟褰€?*/
static void zdog_build_hull(std::vector<ZdogPt> pts, std::vector<ZdogPt> &hull); /* 鍓嶇疆澹版槑 */

/* 鍑稿杈瑰舰濉厖鏈綋锛氳緭鍏ュ繀椤绘槸"宸茬粡鍑搞€佹寜杈规湁搴?鐨勭偣涓诧紙鍑稿寘鎴栧渾瑙掑悗鐨勮疆寤擄級銆?
 * 鍦嗚鍖栦笉閲嶇畻鍑稿寘 鈥斺€?鍚﹀垯鍦嗚鐨勭偣琚啀鍖呬竴灞傝竟锛岃鍙堝皷鍥炲幓浜嗐€?*/
static void zdog_fill_poly(std::vector<ZdogPt> &hull, const unsigned char rgb[3], Target &t,
                           float max_area_frac)
{
    if(hull.size() < 3) return;

    float miny = hull[0].y, maxy = hull[0].y;
    float avgz = 0.0f;
    for(const ZdogPt &p : hull)
    {
        miny = std::min(miny, p.y);
        maxy = std::max(maxy, p.y);
        avgz += p.z;
    }
    avgz /= (float) hull.size();
    /* 鎺ヨ繎杩滃钩闈㈠張閾哄緱寰堝ぇ鐨?hull 閫氬父鏄按闈?鑳屾櫙鏉匡紝鍘嬫垚鍑稿寘浼氱洊浣忓ぉ绌猴紝鐩存帴璺宠繃銆?*/
    float area2 = 0.0f;
    for(size_t i = 0; i < hull.size(); ++i)
    {
        const ZdogPt &a = hull[i];
        const ZdogPt &b = hull[(i + 1) % hull.size()];
        area2 += a.x * b.y - b.x * a.y;
    }
    float area = std::fabs(area2) * 0.5f;
    bool skip_area = false;
    if(std::getenv("ZCAT_DEBUG_FILL"))
    {
        static int s_fill = 0;
        if(s_fill++ < 60)
            std::fprintf(stderr, "[zcat-fill] n=%zu rgb=%u,%u,%u area=%.0f max=%.0f\n",
                         hull.size(), rgb[0], rgb[1], rgb[2], area,
                         (float) t.width * (float) t.height * max_area_frac);
    }
    if(area > (float) t.width * (float) t.height * max_area_frac) return;
    int y0 = std::max(0, (int) std::floor(miny));
    int y1 = std::min(t.height - 1, (int) std::ceil(maxy));
    if(y0 > y1) return;
    unsigned short depth = (unsigned short) std::max(0.0f, std::min(65535.0f,
        (avgz * 0.5f + 0.5f) * 65535.0f));
    const size_t n = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.lit_depth.size() != n) { g_ctx.lit_depth.assign(n, 0xffffu); g_hiz_dirty = true; }
    /* 闈㈢Н寰堝皬鐨勯潰鐗囧湪浣庡垎杈ㄧ巼涓嬫暣鍧楅兘绠?杈圭紭"锛岄€愬儚绱犳贩鍚堜細琚儗鏅█閲婃垚娌欑偣锛?
     * 杩欑被纰庨潰鐩存帴鎸夊疄鑹茶鐩栵紝鏌旇竟鍙暀缁欑湡姝ｇ殑澶栬疆寤撱€?*/
    bool hard = area < 24.0f;
    unsigned char *covp = (g_ctx.cov_acc.size() == n) ? g_ctx.cov_acc.data() : nullptr;
    /* 瀹炲績鍍忕礌鍐欑殑閮芥槸鍚屼竴涓€硷紝棰勫厛鎵撳寘涓€娆°€?*/
    const uint32_t solid = t.pack(rgb[0], rgb[1], rgb[2], 255);
    const bool opaque_fast = !g_ctx.blend ||
                             (g_ctx.blend_src == GL_SRC_ALPHA &&
                              g_ctx.blend_dst == GL_ONE_MINUS_SRC_ALPHA);
    for(int y = y0; y <= y1; ++y)
    {
        float sy = (float) y + 0.5f;
        /* 瑕嗙洊鐜囬渶瑕佷袱涓噰鏍风偣锛氶櫎鍍忕礌涓績澶栧啀鍙栬鍐呬笂涓嬩袱涓瓙鎵弿绾匡紝鍨傜洿鏂瑰悜
         * 鐩稿綋浜?2 鍊嶈秴閲囨牱锛屾按骞虫柟鍚戠敤瑙ｆ瀽閲嶅彔鈥斺€旀枩杈逛笉鍐嶅嚭鐜伴樁姊€?*/
        float lo[2] = { 0.0f, 0.0f }, hi[2] = { 0.0f, 0.0f };
        bool ok[2] = { false, false };
        for(int s = 0; s < 2; ++s)
        {
            float sub = sy + (s == 0 ? -0.25f : 0.25f);
            float xs[2];
            int nx = 0;
            for(size_t i = 0; i < hull.size() && nx < 2; ++i)
            {
                const ZdogPt &a = hull[i];
                const ZdogPt &b = hull[(i + 1) % hull.size()];
                if((a.y <= sub && b.y > sub) || (b.y <= sub && a.y > sub))
                    xs[nx++] = a.x + (sub - a.y) * (b.x - a.x) / (b.y - a.y);
            }
            if(nx < 2) continue;
            ok[s] = true;
            lo[s] = std::min(xs[0], xs[1]) - 0.5f;
            hi[s] = std::max(xs[0], xs[1]) - 0.5f;
        }
        if(!ok[0] && !ok[1]) continue;
        bool aa = zdog_aa_enabled();
        float w[2];
        if(ok[0] && ok[1]) { w[0] = 0.5f; w[1] = 0.5f; }
        else if(ok[0]) { w[0] = 1.0f; w[1] = 0.0f; hi[1] = hi[0]; lo[1] = lo[0]; }
        else { w[0] = 0.0f; w[1] = 1.0f; hi[0] = hi[1]; lo[0] = lo[1]; }
        float lx = std::min(lo[0], lo[1]);
        float rx = std::max(hi[0], hi[1]);
        int xa = (int) std::floor(lx);
        int xb = (int) std::ceil(rx);
        xa = std::max(0, xa);
        xb = std::min(t.width - 1, xb);
        if(xa > xb) continue;
        /* 鍗曡璺ㄥ害涓嶈冻 1.5px 鐨勯潰鐗囷紙娌欑汗銆佺粏楂樺厜锛夊湪浣庡垎杈ㄧ巼涓嬫暣琛岄兘鏄?杈圭紭"锛?
         * 鍗婇€忔槑鍖栦細琚儗鏅█閲婃垚娴呰壊鍣偣锛岃繖绫昏鐩存帴瀹炶壊銆?*/
        bool rowhard = hard || (rx - lx) < 1.5f;
        /* 琛岄鍋忕Щ鍦ㄨ澶栫畻涓€娆★紝琛屽唴鍙敤鑷鐨?di锛氬唴灞傚交搴曟病鏈変箻娉?鍔犳硶銆?*/
        size_t di = (size_t) y * (size_t) t.width + (size_t) xa;
        for(int x = xa; x <= xb; ++x, ++di)
        {
            float cov = 1.0f;
            if(aa && !rowhard)
            {
                float px0 = (float) x - 0.5f, px1 = (float) x + 0.5f;
                float c0 = std::min(hi[0], px1) - std::max(lo[0], px0);
                float c1 = std::min(hi[1], px1) - std::max(lo[1], px0);
                c0 = c0 < 0.0f ? 0.0f : (c0 > 1.0f ? 1.0f : c0);
                c1 = c1 < 0.0f ? 0.0f : (c1 > 1.0f ? 1.0f : c1);
                cov = c0 * w[0] + c1 * w[1];
                if(cov <= 0.0f) continue;
                if(cov > 1.0f) cov = 1.0f;
                cov = 1.0f - (1.0f - cov) * (1.0f - cov);
            }
            if(g_ctx.depth_test)
            {
                unsigned short old = g_ctx.lit_depth[di];
                bool pass = false;
                switch(g_ctx.depth_func)
                {
                case GL_NEVER: pass = false; break;
                /* 褰㈢姸灞傛暣绨囧叡鐢ㄤ竴涓钩鍧囨繁搴︼紝鐩搁偦绨囩畻鍑虹殑鍊间細浜掔浉浜ゆ浛鍑犲崄涓崟浣嶏紝
                 * 涓ユ牸 LESS 浼氭妸浜ょ晫鍍忕礌闅忔満鎷掓帀锛屽舰鎴愪竴鏉＄偣鐘剁紳銆傜暀 1 涓崟浣嶅宸€?*/
                case GL_LESS: pass = depth <= old + 1; break;
                case GL_EQUAL: pass = (depth > old ? depth - old : old - depth) <= 1; break;
                case GL_LEQUAL: pass = depth <= old + 1; break;
                case GL_GREATER: pass = depth > old; break;
                case GL_NOTEQUAL: pass = depth != old; break;
                case GL_GEQUAL: pass = depth >= old; break;
                default: pass = true; break;
                }
                if(!pass) continue;
                if(g_ctx.depth_mask) { g_ctx.lit_depth[di] = depth; g_hiz_dirty = true; }
            }
            if(covp)
            {
                /* 绗竴娆¤鐩栬繖涓儚绱狅紙杩樻槸娓呭睆搴曡壊锛夋墠鎸夎鐩栫巼娣疯壊锛屼箣鍚庡悓涓€鐗╀綋
                 * 鐨勯偦闈㈢洿鎺ュ疄鑹茶ˉ婊★紝淇濊瘉鑹插潡鏄疄鑹层€佽竟缂樺嵈浠嶆槸鏌旂殑銆?*/
                if(covp[di] == 0)
                {
                    /* 瀹屽叏瑕嗙洊鐨勫儚绱犺蛋瀹炲啓锛歜lend_pixel 姣忓儚绱犺涓夋娴偣涔樺姞锛?
                     * 涓€鍧楀疄蹇冭壊鐗囩殑鍐呴儴鍗犵粷澶у鏁帮紝鑳界渷涓€鍗婂～鍏呮椂闂淬€?*/
                    if(cov >= 0.995f && opaque_fast) t.pixels[di] = solid;
                    else blend_pixel(t, di, rgb, cov);
                    covp[di] = (unsigned char) std::min(255.0f, std::max(1.0f, cov * 255.0f));
                }
                else
                {
                    if(opaque_fast) t.pixels[di] = solid;
                    else store_pixel(t, di, (float) rgb[0], (float) rgb[1], (float) rgb[2], 255.0f);
                    covp[di] = 255;
                }
            }
            else
            {
                if(cov >= 0.995f && opaque_fast) t.pixels[di] = solid;
                else blend_pixel(t, di, rgb, cov);
            }
        }
    }
}

/* 鍑稿寘锛堝崟璋冮摼锛夛紝杈撳叆鎸夊€间紶锛屾帓瀹屽簭灏卞湴绠椼€?*/
static void zdog_build_hull(std::vector<ZdogPt> pts, std::vector<ZdogPt> &hull)
{
    hull.clear();
    if(pts.size() < 3) return;
    std::sort(pts.begin(), pts.end(), zdog_pt_less);
    hull.reserve(pts.size() * 2);
    for(size_t i = 0; i < pts.size(); ++i)
    {
        while(hull.size() >= 2 &&
              zdog_cross(hull[hull.size()-2], hull[hull.size()-1], pts[i]) <= 0.0f)
            hull.pop_back();
        hull.push_back(pts[i]);
    }
    size_t lower = hull.size();
    for(size_t i = pts.size(); i-- > 0;)
    {
        while(hull.size() > lower &&
              zdog_cross(hull[hull.size()-2], hull[hull.size()-1], pts[i]) <= 0.0f)
            hull.pop_back();
        hull.push_back(pts[i]);
    }
    if(hull.size() > 1) hull.pop_back();
}

/* 杞粨鍦嗚锛氫袱杞?Chaikin 鎶婂嚫澶氳竟褰㈢殑姣忎釜鎷愯鍒囨帀 1/4銆俍dog 鐨勫舰浣撳嚑涔庢病鏈?
 * 灏栬锛岀鐭炽€佽埞鏉裤€佹矙鍦般€佹按钘诲彾閮借鏄渾瑙掔殑澶氳竟褰紝鑰屼笉鏄‖鎶樼嚎鍥存垚鐨勬澘銆?*/
static void zdog_round_hull(std::vector<ZdogPt> &hull, int iters = 2)
{
    if(hull.size() < 3) return;
    for(int it = 0; it < iters; ++it)
    {
        std::vector<ZdogPt> sm;
        sm.reserve(hull.size() * 2);
        for(size_t i = 0; i < hull.size(); ++i)
        {
            const ZdogPt &a = hull[i];
            const ZdogPt &b = hull[(i + 1) % hull.size()];
            ZdogPt p0, p1;
            p0.x = a.x * 0.75f + b.x * 0.25f;
            p0.y = a.y * 0.75f + b.y * 0.25f;
            p0.z = a.z * 0.75f + b.z * 0.25f;
            p1.x = a.x * 0.25f + b.x * 0.75f;
            p1.y = a.y * 0.25f + b.y * 0.75f;
            p1.z = a.z * 0.25f + b.z * 0.75f;
            sm.push_back(p0);
            sm.push_back(p1);
        }
        hull.swap(sm);
    }
}

static void zdog_fill_hull(std::vector<ZdogPt> &pts, const unsigned char rgb[3], Target &t,
                           float max_area_frac = 0.12f)
{
    if(pts.size() < 3) return;
    std::vector<ZdogPt> hull;
    zdog_build_hull(pts, hull);
    zdog_fill_poly(hull, rgb, t, max_area_frac);
}

/* 鍗曡壊鍦嗚鍧楋細涓€澶х墖"鍦伴潰/宀╁/娌欏湴"鐢?鈥斺€?鏁村潡涓€涓壊锛屾病鏈夋姌闈€?
 * 鎶橀潰鍙暀缁欐湁浣撶Н鐨勭墿浣擄紱搴曢潰瑕佺殑鏄?涓€鏁村潡瀹夐潤鐨勮壊"锛屾湁鎶橀潰灏辫鎴愪袱鍫靛銆?*/
static void zdog_fill_flat_round(std::vector<ZdogPt> &pts, const unsigned char rgb[3], Target &t)
{
    if(pts.size() < 3) return;
    std::vector<ZdogPt> hull;
    zdog_build_hull(pts, hull);
    if(hull.size() < 3) return;
    zdog_round_hull(hull, 2);
    zdog_fill_poly(hull, rgb, t, 1.0f);
}

/* 鍑稿杈瑰舰涓庡崐骞抽潰姹備氦锛歯路p >= d 涓?n路p <= d 鍚勫彇涓€渚э紝閫愯竟 Sutherland鈥揌odgman銆?*/
static void zdog_clip_half(const std::vector<ZdogPt> &poly, float nx, float ny, float d,
                           bool keep_less, std::vector<ZdogPt> &out)
{
    out.clear();
    if(poly.size() < 3) return;
    size_t n = poly.size();
    for(size_t i = 0; i < n; ++i)
    {
        const ZdogPt &a = poly[i];
        const ZdogPt &b = poly[(i + 1) % n];
        float va = nx * a.x + ny * a.y - d;
        float vb = nx * b.x + ny * b.y - d;
        if(!keep_less) { va = -va; vb = -vb; }
        if(va >= 0.0f) out.push_back(a);
        if((va >= 0.0f) != (vb >= 0.0f) && std::fabs(va - vb) > 1e-6f)
        {
            float w = va / (va - vb);
            ZdogPt m;
            m.x = a.x + (b.x - a.x) * w;
            m.y = a.y + (b.y - a.y) * w;
            m.z = a.z + (b.z - a.z) * w;
            out.push_back(m);
        }
    }
}

/* Zdog 鐨?闈?锛氫竴涓墿浣撳彧鍑轰竴鍧楄疆寤?+ 涓€鍒€鍒嗛潰銆?
 * 娌块暱杞存硶鍚戞妸瀹冨垏鎴?杩庡厜闈?/ 鑳屽厜闈?涓ょ墖骞宠壊 鈥斺€?鍦嗘煴鍥犳鏈変晶闈㈡槑鏆椼€?
 * 绠变綋鏈夋闈㈠拰渚ч潰銆佸彾鐗囨湁鎶樼棔銆侀敟鐨勬枩闈篃鍒嗘垚涓ゅ潡锛岄兘涓嶉渶瑕佸钩婊戞槑鏆椼€?
 * 杩欏氨鏄?Zdog 閲屾柟浣?/ 鍦嗘煴 / 涓夋１閿?/ 鍦嗛敟鍦ㄥ睆骞曚笂鐨勬牱瀛愩€?*/
static void zdog_fill_hull_facet(std::vector<ZdogPt> &pts, const unsigned char rgb[3], Target &t,
                                 float tone_hi = 1.07f, float tone_lo = 0.83f)
{
    std::vector<ZdogPt> hull;
    zdog_build_hull(pts, hull);
    if(hull.size() < 3) return;
    /* 鍦嗚锛歓dog 鐨勮疆寤撳嚑涔庢病鏈夊皷瑙掋€傚嚫鍖呯洿鎺ュ～锛岀鐭?鑸规澘/娌欏湴浼氶暱鎴愪竴鍧?
     * 澶氳竟褰㈢‖鏉匡紱涓よ疆 Chaikin 鎶婃瘡涓嫄瑙掑垏鎺?1/4锛屽緱鍒板渾瑙掑杈瑰舰 鈥斺€?褰㈢姸杩?
     * 璁ゅ緱鍑烘潵锛岃竟瑙掑嵈涓嶅啀鍍忔姌绾裤€傜偣鏁懊? 浣嗕粛鏄釜浣嶆暟鍒颁簩鍗佸嚭澶达紝濉厖浠ｄ环涓嶅彉銆?
     * 鍙灞忓箷涓婂澶х殑鍧楀仛锛氬皬楸煎皬鐭冲瓙鐨勫皷瑙掓湰鏉ュ氨鐪嬩笉娓呫€?*/
    {
        float ex = 0.0f, ey = 0.0f;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for(const ZdogPt &p : hull)
        {
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
        }
        ex = x1 - x0; ey = y1 - y0;
        if(std::max(ex, ey) >= 30.0f) zdog_round_hull(hull, 2);
    }
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for(const ZdogPt &p : hull)
    {
        minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
        miny = std::min(miny, p.y); maxy = std::max(maxy, p.y);
    }
    float cw = maxx - minx, chh = maxy - miny;
    if(cw < 3.0f && chh < 3.0f) return;
    /* 楂樼槮鐨勭墿浣撶珫鐫€鍒囷紙宸﹁繋鍏夈€佸彸鑳屽厜锛夛紝妯鐨勭墿浣撴í鐫€鍒囷紙涓婅繋鍏夈€佷笅鑳屽厜锛夈€?*/
    float nxv = 0.0f, nyv = 0.0f, dcut = 0.0f;
    if(chh > cw) { nxv = 1.0f; dcut = minx + cw * 0.40f; }
    else          { nyv = 1.0f; dcut = miny + chh * 0.38f; }
    unsigned char clo[3], chi[3];
    for(int c = 0; c < 3; ++c)
    {
        clo[c] = (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[c] * tone_lo));
        chi[c] = (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[c] * tone_hi));
    }
    std::vector<ZdogPt> half_a, half_b;
    zdog_clip_half(hull, nxv, nyv, dcut, false, half_a);   /* 鑳屽厜閭ｅ崐 */
    zdog_clip_half(hull, nxv, nyv, dcut, true,  half_b);   /* 杩庡厜閭ｅ崐 */
    /* 鑳屽厜闈㈡斁澶?1.5% 涓庤繋鍏夐潰鍜悎锛岄伩鍏嶄袱鐗囦箣闂存紡鍑哄簳鑹茬粏缂濄€?*/
    if(half_a.size() >= 3)
    {
        float cx = 0.0f, cy = 0.0f;
        for(const ZdogPt &p : half_a) { cx += p.x; cy += p.y; }
        cx /= (float) half_a.size(); cy /= (float) half_a.size();
        for(ZdogPt &p : half_a) { p.x = cx + (p.x - cx) * 1.015f; p.y = cy + (p.y - cy) * 1.015f; }
        zdog_fill_hull(half_a, clo, t, 0.30f);
    }
    if(half_b.size() >= 3)
    {
        float cx = 0.0f, cy = 0.0f;
        for(const ZdogPt &p : half_b) { cx += p.x; cy += p.y; }
        cx /= (float) half_b.size(); cy /= (float) half_b.size();
        for(ZdogPt &p : half_b) { p.x = cx + (p.x - cx) * 1.015f; p.y = cy + (p.y - cy) * 1.015f; }
        zdog_fill_hull(half_b, chi, t, 0.30f);
    }
}

static void zdog_fill_blob(std::vector<ZdogPt> &pts, const unsigned char rgb[3],
                           Target &t, unsigned short depth);

/* ---- 褰㈢姸鏃忓垽瀹氾細鏂瑰舰 / 鍦嗘煴 / 鍦嗛敟 / 鐞?----
 * 涔嬪墠鎵€鏈夋嫙鍚堥兘鍙戠敓鍦ㄥ睆骞曠┖闂达紙鍑稿寘 + 涓€鍒€鍒嗛潰锛夛紝鎵€浠ョ強鐟氥€佸博鐭炽€佹矇鑸瑰叏閮?
 * 闀挎垚涓€鍧楁澘鎴栦竴涓法澶х殑閲嶅彔妞渾銆俍dog 鐨勮鎰熸潵鑷?鍏堣鍑鸿繖鏄釜浠€涔堝熀鍏冿紝鍐嶆寜
 * 鍩哄厓鐢诲畠鐨勯潰"锛氭柟浣撴槸涓変釜鍙闈㈠悇涓€鐗囧钩鑹诧紝鍦嗘煴鏄晶闈竴鏉″疄蹇冭疆寤撳姞绔洊锛?
 * 鍦嗛敟绔洊鏇村皬锛岀悆灏辨槸涓€涓渾銆傚垽瀹氬彧鐢ㄧ墿浣撶┖闂寸殑浜岄樁鐭╁拰涓夎酱璺ㄥ害姣?鈥斺€?鍑犲崄涓?
 * 鐐广€佸叚杞箓杩唬锛屾瘮閫愪笁瑙掑舰骞虫秱渚垮疁锛岃€岃疆寤撴槸骞插噣鐨勭洿杈瑰拰鍦嗚銆?*/
struct ZdogPrim
{
    int kind;                /* 0 = 鐞? 1 = 鏂逛綋, 2 = 鍦嗘煴, 3 = 鍦嗛敟 */
    float c[3];              /* 涓績锛堢墿浣撶┖闂达級 */
    float u[3], v[3], w[3];  /* 涓夋牴姝ｄ氦杞达紝u 涓轰富杞?*/
    float lu, lv, lw;        /* 涓夎酱鍏ㄩ暱 */
    float ra, rb;            /* 涓ょ鎴潰鍗婂緞锛堝渾鏌?鍦嗛敟鐢級 */
    float res;               /* 鐐逛簯鍒板熀鍏冭〃闈㈢殑骞冲潎褰掍竴鍖栧亸宸細瓒婂ぇ瓒?涓嶅儚杩欎釜褰? */
};

static void zc_cross3(const float a[3], const float b[3], float o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static float zc_dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void zc_norm3(float a[3])
{
    float l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if(l < 1e-9f)
    {
        a[0] = 1.0f; a[1] = 0.0f; a[2] = 0.0f;
        return;
    }
    a[0] /= l; a[1] /= l; a[2] /= l;
}

/* 涓存椂褰掑洜鐢細褰㈢姸鎷熷悎 / 鍩哄厓濉厖鍚勮嚜鍚冩帀澶氬皯姣銆傚彧鍦?ZCAT_TIME_PRIM 鎵撳紑鏃惰銆?*/
static double g_zc_fit_ms = 0.0, g_zc_prim_ms = 0.0;
/* 璇婃柇锛氭瘡甯у湪"鐗╀綋鍒嗘"鍜?褰㈢姸缁樺埗"閲屽悇鑺卞灏戙€佺敾浜嗗灏戝潡銆?*/
static double g_zc_seg_ms = 0.0, g_zc_item_ms = 0.0;
static long long g_zc_item_n = 0;
static double g_seg_a = 0.0, g_seg_b = 0.0, g_seg_c = 0.0;
static int g_zc_fit_n = 0, g_zc_prim_n = 0;
struct ZcTimer
{
    std::chrono::steady_clock::time_point t0;
    double *acc;
    ZcTimer(double *a) : acc(a)
    {
        if(acc) t0 = std::chrono::steady_clock::now();
    }
    ~ZcTimer()
    {
        if(!acc) return;
        *acc += std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();
    }
};
static bool zc_time_on()
{
    static int cached = -1;
    if(cached < 0) cached = std::getenv("ZCAT_TIME_PRIM") ? 1 : 0;
    return cached != 0;
}

static bool zdog_fit_prim(const std::vector<ZdogPt> &o, ZdogPrim &pr)
{
    bool timing = zc_time_on();
    ZcTimer tm(timing ? &g_zc_fit_ms : nullptr);
    if(timing) ++g_zc_fit_n;
    if(o.size() < 9) return false;
    float m[3] = {0.0f, 0.0f, 0.0f};
    for(const ZdogPt &p : o)
    {
        m[0] += p.x; m[1] += p.y; m[2] += p.z;
    }
    m[0] /= (float) o.size(); m[1] /= (float) o.size(); m[2] /= (float) o.size();
    double cxx = 0, cxy = 0, cxz = 0, cyy = 0, cyz = 0, czz = 0;
    for(const ZdogPt &p : o)
    {
        double x = (double) p.x - (double) m[0];
        double y = (double) p.y - (double) m[1];
        double z = (double) p.z - (double) m[2];
        cxx += x * x; cxy += x * y; cxz += x * z;
        cyy += y * y; cyz += y * z; czz += z * z;
    }
    /* 涓昏酱锛氬崗鏂瑰樊鐭╅樀骞傝凯浠ｏ紝鍏疆瓒冲锛堣捣濮嬪悜閲忛伩寮€鍧愭爣杞达紝闃查€€鍖栵級銆?*/
    float au[3] = {1.0f, 0.37f, 0.19f};
    zc_norm3(au);
    for(int it = 0; it < 6; ++it)
    {
        float nx = (float) (cxx * au[0] + cxy * au[1] + cxz * au[2]);
        float ny = (float) (cxy * au[0] + cyy * au[1] + cyz * au[2]);
        float nz = (float) (cxz * au[0] + cyz * au[1] + czz * au[2]);
        au[0] = nx; au[1] = ny; au[2] = nz;
        zc_norm3(au);
    }
    float up[3] = {0.0f, 1.0f, 0.0f};
    if(std::fabs(au[1]) > 0.9f)
    {
        up[0] = 1.0f; up[1] = 0.0f; up[2] = 0.0f;
    }
    float av[3], aw[3];
    zc_cross3(au, up, av);
    zc_norm3(av);
    zc_cross3(au, av, aw);
    zc_norm3(aw);
    float mn[3] = {1e18f, 1e18f, 1e18f}, mx[3] = {-1e18f, -1e18f, -1e18f};
    float ra = 0.0f, rb = 0.0f;
    float pu_last = 0.0f;
    for(const ZdogPt &p : o)
    {
        float d[3] = {p.x - m[0], p.y - m[1], p.z - m[2]};
        pu_last = zc_dot3(d, au);
        if(mn[0] > mx[0]){}
        float pv = zc_dot3(d, av), pw = zc_dot3(d, aw);
        float vals[3] = {pu_last, pv, pw};
        for(int k = 0; k < 3; ++k)
        {
            mn[k] = std::min(mn[k], vals[k]);
            mx[k] = std::max(mx[k], vals[k]);
        }
    }
    float lu = mx[0] - mn[0], lv = mx[1] - mn[1], lw = mx[2] - mn[2];
    if(lu < 1e-5f || lv < 1e-5f || lw < 1e-5f) return false;
    /* 涓ょ鎴潰鍗婂緞锛氱鐐?18% 鍘氬害鍐呮墍鏈夌偣鐨勫緞鍚戜笂鐣屻€?*/
    for(const ZdogPt &p : o)
    {
        float d[3] = {p.x - m[0], p.y - m[1], p.z - m[2]};
        float pu = zc_dot3(d, au), pv = zc_dot3(d, av), pw = zc_dot3(d, aw);
        float rad = std::sqrt(pv * pv + pw * pw);
        if(pu < mn[0] + 0.18f * lu) ra = std::max(ra, rad);
        if(pu > mx[0] - 0.18f * lu) rb = std::max(rb, rad);
    }
    float lmax = std::max(lu, std::max(lv, lw));
    float lmin = std::min(lu, std::min(lv, lw));
    float rnd = std::min(lv, lw) / std::max(lv, lw);
    if(lu > 1.42f * std::max(lv, lw) && rnd > 0.62f)
    {
        /* 缁嗛暱涓旀埅闈㈡帴杩戝渾锛氬渾鏌憋紝涓ょ鍗婂緞宸緱澶氬氨鏄渾閿ワ紙鐝婄憵鏋濄€佹鏉嗐€侀敟浣擄級銆?*/
        float rmax = std::max(ra, rb), rmin = std::min(ra, rb);
        pr.kind = (rmin > 0.05f * rmax && rmax > 1.7f * rmin) ? 3 : 2;
    }
    else if(lmin > 0.68f * lmax) pr.kind = 0;    /* 涓夎酱鐩稿綋锛氱悆 */
    else
    {
        /* 鏂逛綋鍙"鏈夊帤搴?鐨勶細涓夎酱閲屾渶鐭偅杞翠笉鑳藉お钖勩€傚儚楸艰韩銆佽埞澹炽€佸彾鐗囪繖绉?
         * 钖勭墖锛屾寜鏂逛綋鐢讳細鎶婂鎺ョ洅鐨勭┖闅欎篃娑備笂鑹诧紙鐩搁偦鐗╀綋琚硦鍦ㄤ竴璧凤級锛?
         * 杩欑被鏀硅蛋杞粨 + 鍒嗛潰锛屽舰鐘惰窡鐫€鐪熷疄澶栧舰璧般€?*/
        float mid = std::max(std::min(lv, lw), std::min(lu, std::max(lv, lw)));
        pr.kind = (lmin > 0.42f * mid) ? 1 : 4;
    }
    pr.c[0] = m[0] + au[0] * (mn[0] + mx[0]) * 0.5f;
    pr.c[1] = m[1] + au[1] * (mn[0] + mx[0]) * 0.5f;
    pr.c[2] = m[2] + au[2] * (mn[0] + mx[0]) * 0.5f;
    for(int k = 0; k < 3; ++k)
    {
        pr.u[k] = au[k]; pr.v[k] = av[k]; pr.w[k] = aw[k];
    }
    pr.lu = lu; pr.lv = lv; pr.lw = lw;
    pr.ra = (ra > 0.0f) ? ra : 0.5f * std::min(lv, lw);
    pr.rb = (rb > 0.0f) ? rb : 0.5f * std::min(lv, lw);
    /* 娈嬪樊锛氱偣浜戝埌"杩欎釜鍩哄厓琛ㄩ潰"鐨勫钩鍧囧綊涓€鍖栧亸宸€俍dog 鐨勫舰浣撴槸**鐪熼暱鎴?*閭ｄ釜
     * 鍩哄厓鎵嶇敾鎴愰偅涓熀鍏冿紱宸お澶氬氨纭涓嶄笂 鈥斺€?姣斿杩炰綋鐨勬湁鏈哄舰鐘跺鎴愭煴/鐩掑悗锛?
     * 閮ㄤ欢涔嬮棿瀵逛笉涓婏紝鐢婚潰璇绘垚涓€鎴埅棣欒偁銆傝繖绫昏閫€鍥?鍦嗚杞粨"銆?*/
    float resid = 0.0f;
    for(const ZdogPt &p : o)
    {
        float d[3] = {p.x - pr.c[0], p.y - pr.c[1], p.z - pr.c[2]};
        float pu = zc_dot3(d, au), pv = zc_dot3(d, av), pw = zc_dot3(d, aw);
        float q = 1.0f;
        if(pr.kind == 1)
        {
            q = std::max(std::fabs(pu) / (0.5f * std::max(1e-6f, lu)),
                 std::max(std::fabs(pv) / (0.5f * std::max(1e-6f, lv)),
                          std::fabs(pw) / (0.5f * std::max(1e-6f, lw))));
        }
        else if(pr.kind == 2 || pr.kind == 3)
        {
            float uu = (lu > 1e-6f) ? (pu + 0.5f * lu) / lu : 0.5f;
            uu = std::max(0.0f, std::min(1.0f, uu));
            float rr2 = pr.ra + (pr.rb - pr.ra) * uu;
            float rad = std::sqrt(pv * pv + pw * pw);
            q = (rr2 > 1e-6f) ? rad / rr2 : 1.0f;
        }
        else
        {
            float x = pu / (0.5f * std::max(1e-6f, lu));
            float y = pv / (0.5f * std::max(1e-6f, lv));
            float z = pw / (0.5f * std::max(1e-6f, lw));
            q = std::sqrt(x * x + y * y + z * z);
        }
        resid += std::fabs(q - 1.0f);
    }
    pr.res = resid / (float) o.size();
    return true;
}

/* 鐗╀綋绌洪棿鐐?鈫?灞忓箷锛屾槧灏勭害瀹氫笌 draw_primitive 閲岀殑鎵嬬畻瀹屽叏涓€鑷淬€?*/
static bool zdog_prim_project(const float p[3], const float mvp[16],
                              int vx, int vy, int vw, int vh, int th, ZdogPt &out)
{
    float cx = mvp[0] * p[0] + mvp[4] * p[1] + mvp[8] * p[2] + mvp[12];
    float cy = mvp[1] * p[0] + mvp[5] * p[1] + mvp[9] * p[2] + mvp[13];
    float cz = mvp[2] * p[0] + mvp[6] * p[1] + mvp[10] * p[2] + mvp[14];
    float cw = mvp[3] * p[0] + mvp[7] * p[1] + mvp[11] * p[2] + mvp[15];
    if(!(cw > 1e-5f)) return false;
    if(!(std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz) && std::isfinite(cw))) return false;
    float nx, ny;
    float clip[4] = {cx, cy, cz, cw};
    zdog_ndc(clip, nx, ny);
    out.x = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
    out.y = (float) th - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
    out.z = cz / cw;
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

/* 娉曠嚎锛堢墿浣撶┖闂达級鈫?瑁佸壀绌洪棿锛屽啀鐢ㄥ拰閫愰潰鐗囦竴鑷寸殑涓夋。鏄庡害閲忓寲锛?
 * 涓嶇鐗╀綋鎬庝箞杞紝璇诲嚭鏉ラ兘鏄?Zdog 閭ｇ"涓€鐗囦寒闈€佷竴鐗囦腑闂撮潰銆佷竴鐗囨殫闈?銆?*/
static void zdog_prim_tone(const float n[3], const float mvp[16], const unsigned char rgb[3],
                           float tone_mid, float tone_hi, float tone_lo, unsigned char out[3])
{
    float nx = mvp[0] * n[0] + mvp[4] * n[1] + mvp[8] * n[2];
    float ny = mvp[1] * n[0] + mvp[5] * n[1] + mvp[9] * n[2];
    float nz = mvp[2] * n[0] + mvp[6] * n[1] + mvp[10] * n[2];
    float l = std::sqrt(nx * nx + ny * ny + nz * nz);
    float shade = tone_mid;
    if(l > 1e-6f)
    {
        float d = std::fabs((nx * -0.42f + ny * -0.55f + nz * -0.72f) / l);
        shade = d > 0.62f ? tone_hi : (d > 0.33f ? tone_mid : tone_lo);
    }
    for(int c = 0; c < 3; ++c)
        out[c] = (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[c] * shade));
}

/* ---- 閰嶈壊褰掓嫝 ----
 * Zdog 瑙傛劅鏈変竴鍗婃潵鑷厤鑹诧細涓€濂楁湁闄愮殑銆佸悓鑹茬浉鍒嗘。鐨勫钩娑傝壊锛岃€屼笉鏄粠璐村浘涓?
 * 骞冲潎鍑烘潵鐨勫嚑鍗佺鐩歌繎鑴忚壊銆傛妸姣忎釜 draw 鐨勪富鑹插帇鍒?
 *   鑹茬浉 15掳 缃戞牸 脳 楗卞拰搴?0.24~0.66 脳 鏄庡害 7 绾ф
 * 涔嬪悗锛屽悓涓€鐗囩強鐟氱殑鍑犱釜闈㈣嚜鐒惰惤鍦ㄥ悓鑹茬殑鐩搁偦涓ゆ。锛屼笉鍚岀墿浠剁殑棰滆壊涔熶簰鐩稿挰寰椾綇銆?*/
static float zdog_bg_hue(void); /* 鍓嶇疆澹版槑锛歨armonize 瑕佺敤瀹冨仛"涓€ц壊缁熶竴鍐疯皟" */

static void zdog_harmonize(const unsigned char in[3], unsigned char out[3])
{
    float r = (float) in[0] / 255.0f, g = (float) in[1] / 255.0f, b = (float) in[2] / 255.0f;
    float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
    float v = mx, s = (mx > 1e-6f) ? (mx - mn) / mx : 0.0f;
    float h = 0.0f;
    if(mx > 1e-6f && mx - mn > 1e-6f)
    {
        if(mx == r)      h = 60.0f * std::fmod((g - b) / (mx - mn), 6.0f);
        else if(mx == g) h = 60.0f * ((b - r) / (mx - mn) + 2.0f);
        else             h = 60.0f * ((r - g) / (mx - mn) + 4.0f);
    }
    if(h < 0.0f) h += 360.0f;
    /* 涓€ц壊锛堥噾灞炪€佺櫧楸艰倸銆佺伆鐭冲ご銆佹矙锛夛細涓嶇暀鍦?鏃犲僵鑹?锛岃€屾槸缁熶竴鏌撲笂涓€灞?
     * 鍦烘櫙鐨勫喎璋冦€備竴寮犵敾閲岀殑鐏板鏋滀笉缁熶竴锛岀敾闈㈠氨姘歌繙"鑴?锛涚粺涓€浜嗭紝鐏板弽鑰屾垚浜?
     * 杩炴帴鍚勭棰滆壊鐨勮兌姘淬€?*/
    if(s < 0.20f)
    {
        h = zdog_bg_hue();
        s = 0.16f;
    }
    /* 鑹茬浉鍙繚鐣?7 涓敋鐐广€?5掳 缃戞牸绛変簬 24 涓壊鏃忥紝鐢婚潰閲岀殑姣忔牱涓滆タ閮藉悇鍗犱竴鏃忥紝
     * 浜庢槸"浠€涔堥鑹查兘鏈?= 涓嶅拰璋愶紱Zdog 鐨勬暣榻愭劅鏉ヨ嚜涓€寮?*寰堝皬鐨勮壊鏉?*锛?
     * 鐝婄憵绾?/ 娌欐 / 鑺ラ粍 / 姗勬缁?/ 闈?/ 鐭虫澘钃?/ 鐜孩銆備换浣曢鑹插厛褰掑埌鏈€杩戠殑涓€鏃忥紝
     * 鍚屾棌涔嬮棿鍙潬鏄庡害鍒嗗眰鍖哄垎銆?*/
    static const float hue_anchor[7] = {8.0f, 32.0f, 48.0f, 95.0f, 190.0f, 212.0f, 340.0f};
    int hb = 0;
    float hd = 1e9f;
    for(int i = 0; i < 7; ++i)
    {
        float d = std::fabs(h - hue_anchor[i]);
        if(d > 180.0f) d = 360.0f - d;
        if(d < hd) { hd = d; hb = i; }
    }
    h = hue_anchor[hb];
    /* 楗卞拰搴︿笁妗ｏ細浣庨ケ鍜屾槸鍩鸿皟锛?.16锛夛紝涓。浜や唬鏉愯川锛?.32锛夛紝楂橀ケ鍜屽彧鐣欑粰
     * 鐝婄憵銆侀奔韬笂鐪熸瑕佽烦鍑烘潵鐨勯偅涓€鍧楋紙0.46锛夈€傝繃鑹崇殑涓€寰嬪帇鍥?0.46銆?*/
    static const float sat_band[3] = {0.16f, 0.32f, 0.46f};
    int sb = 0;
    for(int i = 1; i < 3; ++i)
        if(std::fabs(sat_band[i] - s) < std::fabs(sat_band[sb] - s)) sb = i;
    s = sat_band[sb];
    /* 鏄庡害 4 绾ф锛?0% 涓€妗ｏ紝璇昏捣鏉ユ槸"璁捐杩囩殑鍥涚骇鑹?銆?*/
    static const float rung[4] = {0.34f, 0.50f, 0.66f, 0.82f};
    int best = 0;
    for(int i = 1; i < 4; ++i)
        if(std::fabs(rung[i] - v) < std::fabs(rung[best] - v)) best = i;
    v = rung[best];
    /* HSV 鈫?RGB */
    float c = v * s, x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rr = 0, gg = 0, bb = 0;
    if(h < 60)       { rr = c; gg = x; }
    else if(h < 120) { rr = x; gg = c; }
    else if(h < 180) { gg = c; bb = x; }
    else if(h < 240) { gg = x; bb = c; }
    else if(h < 300) { rr = x; bb = c; }
    else             { rr = c; bb = x; }
    out[0] = (unsigned char) std::max(0.0f, std::min(255.0f, (rr + m) * 255.0f));
    out[1] = (unsigned char) std::max(0.0f, std::min(255.0f, (gg + m) * 255.0f));
    out[2] = (unsigned char) std::max(0.0f, std::min(255.0f, (bb + m) * 255.0f));
}

static void zdog_hsv_rgb(float h, float s, float v, unsigned char out[3])
{
    float c = v * s, x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c, rr = 0, gg = 0, bb = 0;
    if(h < 60)       { rr = c; gg = x; }
    else if(h < 120) { rr = x; gg = c; }
    else if(h < 180) { gg = c; bb = x; }
    else if(h < 240) { gg = x; bb = c; }
    else if(h < 300) { rr = x; bb = c; }
    else             { rr = c; bb = x; }
    out[0] = (unsigned char) std::max(0.0f, std::min(255.0f, (rr + m) * 255.0f));
    out[1] = (unsigned char) std::max(0.0f, std::min(255.0f, (gg + m) * 255.0f));
    out[2] = (unsigned char) std::max(0.0f, std::min(255.0f, (bb + m) * 255.0f));
}

/* 鍦烘櫙搴曡壊灞炰簬"鍐疯壊涓夋棌"閲岀殑鍝竴鏃忋€傛暣灞忎竴澶у潡鐨勫湴闈?宀╁褰掑埌杩欎竴鏃忥紝
 * 澶у潡涔嬮棿灏变笉鍐嶆槸涓€涓潚涓€涓豢涓€涓鐨勪簰鐩告墦鏋躲€?*/
static float zdog_bg_hue(void)
{
    float r = g_ctx.clear_color[0], g = g_ctx.clear_color[1], b = g_ctx.clear_color[2];
    float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
    float h = 195.0f;
    if(mx - mn > 1e-5f)
    {
        if(mx == r)      h = 60.0f * std::fmod((g - b) / (mx - mn), 6.0f);
        else if(mx == g) h = 60.0f * ((b - r) / (mx - mn) + 2.0f);
        else             h = 60.0f * ((r - g) / (mx - mn) + 4.0f);
        if(h < 0.0f) h += 360.0f;
    }
    static const float bg_anchor[3] = {95.0f, 190.0f, 212.0f};
    int hb = 1; float hd = 1e9f;
    for(int i = 0; i < 3; ++i)
    {
        float d = std::fabs(h - bg_anchor[i]);
        if(d > 180.0f) d = 360.0f - d;
        if(d < hd) { hd = d; hb = i; }
    }
    return bg_anchor[hb];
}

/* 缂撳瓨閲屽瓨鐨勪竴鐗囧杈瑰舰锛氬睆骞曞潗鏍?+ 宸茬粡绠楀ソ鐨勯鑹层€?*/
struct ZCPoly
{
    std::vector<ZdogPt> p;
    unsigned char rgb[3];
};

/* 缂撳瓨閲屽瓨鐨勪竴涓舰鐘躲€?*/
struct ZCShape
{
    int kind;                       /* 0 = 鍦?妞渾, 1 = 鍒嗛潰澶氳竟褰? 2 = 骞宠壊杞粨, 3 = 宸茬儤濂界殑澶氱墖 */
    std::vector<ZdogPt> pts;        /* 绨囧唴椤剁偣锛堥噸鏀炬椂閲嶆柊鎷熷悎锛屾嫙鍚堟湰韬緢渚垮疁锛?*/
    unsigned char rgb[3];
    unsigned short dep;
    std::vector<ZCPoly> polys;      /* kind 3 鐢細姣忕墖澶氳竟褰?+ 鑷繁鐨勯鑹诧紝閲嶆斁鍙～涓嶅垽褰?*/
};

/* 鎸夊熀鍏冪敾锛氭柟浣撶敾鍙鐨勯潰锛涘渾鏌?鍦嗛敟鐢讳晶闈?+ 杩滆繎涓や釜绔洊銆傝繑鍥炴槸鍚︾敾鎴愩€?
 * bake 闈炵┖鏃舵妸姣忎竴鐗囧疄闄呭～鍏呯殑澶氳竟褰㈣繛鍚岄鑹茶涓嬫潵锛屼緵缂撳瓨閲嶆斁銆?*/
static bool zdog_fill_prim_impl(const ZdogPrim &pr, const float mvp[16],
                                int vx, int vy, int vw, int vh, int th,
                                Target &t, const unsigned char rgb[3],
                                std::vector<ZCPoly> *bake, int maxfaces)
{
    bool timing = zc_time_on();
    ZcTimer tm(timing ? &g_zc_prim_ms : nullptr);
    if(timing) ++g_zc_prim_n;
    auto fill = [&](std::vector<ZdogPt> &poly, unsigned char *cc) {
        zdog_fill_hull(poly, cc, t, 0.30f);
        if(bake)
        {
            ZCPoly pl;
            pl.p = poly;
            for(int c = 0; c < 3; ++c) pl.rgb[c] = cc[c];
            bake->push_back(pl);
        }
    };
    unsigned char c_hi[3], c_mid[3], c_lo[3];
    if(pr.kind == 1)
    {
        /* 鍏釜瑙掞細卤u 鍗婇暱銆伮眝 鍗婂銆伮眞 鍗婂帤銆備綅搴?(u,v,w) 鈫?bit0/1/2銆?*/
        float corn[8][3];
        int okc = 0;
        for(int i = 0; i < 8; ++i)
        {
            float su = (i & 1) ? 1.0f : -1.0f;
            float sv = (i & 2) ? 1.0f : -1.0f;
            float sw = (i & 4) ? 1.0f : -1.0f;
            for(int k = 0; k < 3; ++k)
                corn[i][k] = pr.c[k] + pr.u[k] * su * pr.lu * 0.5f +
                             pr.v[k] * sv * pr.lv * 0.5f + pr.w[k] * sw * pr.lw * 0.5f;
        }
        struct Face
        {
            int idx[4];
            float n[3];
            float dep;
        } faces[6];
        int nf = 0;
        for(int a = 0; a < 3; ++a)
        {
            const float *b = (a == 0) ? pr.u : (a == 1 ? pr.v : pr.w);
            for(int s = 0; s < 2; ++s)
            {
                int want = s ? 1 : 0;
                Face &f = faces[nf];
                int cnt = 0;
                for(int i = 0; i < 8; ++i)
                {
                    int bit = (i >> a) & 1;
                    if(bit == want) f.idx[cnt++] = i;
                }
                float sg = s ? 1.0f : -1.0f;
                for(int k = 0; k < 3; ++k) f.n[k] = b[k] * sg;
                f.dep = 0.0f;
                ++nf;
            }
        }
        /* 閫愪釜闈㈡姇褰憋紝鐢ㄩ潰鍐呴《鐐瑰钩鍧囨繁搴﹂€夊彲瑙佺殑涓変釜锛堝嚫浣撴渶杩戠殑涓夐潰灏辨槸瑙佸埌鐨勪笁闈級銆?*/
        ZdogPt proj[6][4];
        int nproj[6] = {0, 0, 0, 0, 0, 0};
        for(int fi = 0; fi < 6; ++fi)
        {
            float dsum = 0.0f;
            int got = 0;
            for(int q = 0; q < 4; ++q)
            {
                float p[3] = {corn[faces[fi].idx[q]][0], corn[faces[fi].idx[q]][1],
                              corn[faces[fi].idx[q]][2]};
                if(!zdog_prim_project(p, mvp, vx, vy, vw, vh, th, proj[fi][q])) continue;
                dsum += proj[fi][q].z;
                ++got;
            }
            if(got < 4) continue;
            faces[fi].dep = dsum * 0.25f;
            nproj[fi] = 4;
        }
        int order[6] = {0, 1, 2, 3, 4, 5};
        for(int i = 0; i < 6; ++i)
            for(int j = i + 1; j < 6; ++j)
                if(nproj[order[j]] && nproj[order[i]] && faces[order[j]].dep < faces[order[i]].dep)
                {
                    int tmp = order[i]; order[i] = order[j]; order[j] = tmp;
                }
        int drawn = 0;
        float first_area = 0.0f;
        for(int oi = 5; oi >= 0 && drawn < maxfaces; --oi)   /* 鐢辫繙鍒拌繎锛屽彧鐢绘渶杩戝嚑闈?*/
        {
            int fi = order[oi];
            if(!nproj[fi]) continue;
            /* 闈㈣秺灏忚秺涓嶅€硷細缁嗘潯闈紙钖勬澘渚ч潰銆佽创杈归偅涓€鏉★級鐪佹帀涓嶇敾锛?
             * 灏戞秱涓€閬嶅儚绱狅紝褰綋鐨勪笁缁存劅鐢辨渶澶х殑閭ｄ竴闈㈠姞绗簩闈㈠氨澶熶簡銆?*/
            float area = 0.0f;
            for(int q = 0; q < 4; ++q)
            {
                const ZdogPt &a = proj[fi][q];
                const ZdogPt &b = proj[fi][(q + 1) % 4];
                area += a.x * b.y - b.x * a.y;
            }
            area = std::fabs(area) * 0.5f;
            if(drawn == 0) first_area = area;
            else if(drawn >= 2 || area < 0.22f * first_area) continue;
            unsigned char cc[3];
            zdog_prim_tone(faces[fi].n, mvp, rgb, 0.90f, 1.10f, 0.66f, cc);
            std::vector<ZdogPt> poly(proj[fi], proj[fi] + 4);
            fill(poly, cc);
            ++drawn;
        }
        (void) okc;
        return drawn >= std::min(2, maxfaces);
    }
    /* 鍦嗘煴 / 鍦嗛敟锛氫袱绔悇涓€鍦堢偣锛屾暣绨囪疆寤撳綋渚ч潰锛岀鐩栨寜杩滆繎鍒嗗紑鐢汇€?*/
    const int RING = 12;
    float A[3], B[3];
    for(int k = 0; k < 3; ++k)
    {
        A[k] = pr.c[k] - pr.u[k] * pr.lu * 0.5f;
        B[k] = pr.c[k] + pr.u[k] * pr.lu * 0.5f;
    }
    std::vector<ZdogPt> ringA, ringB;
    ringA.reserve(RING); ringB.reserve(RING);
    float depA = 0.0f, depB = 0.0f;
    for(int i = 0; i < RING; ++i)
    {
        float ang = 6.2831853f * (float) i / (float) RING;
        float cs = std::cos(ang), sn = std::sin(ang);
        float dir[3];
        for(int k = 0; k < 3; ++k) dir[k] = pr.v[k] * cs + pr.w[k] * sn;
        float pa[3], pb[3];
        for(int k = 0; k < 3; ++k)
        {
            pa[k] = A[k] + dir[k] * pr.ra;
            pb[k] = B[k] + dir[k] * pr.rb;
        }
        ZdogPt qa, qb;
        if(!zdog_prim_project(pa, mvp, vx, vy, vw, vh, th, qa) ||
           !zdog_prim_project(pb, mvp, vx, vy, vw, vh, th, qb))
            return false;
        ringA.push_back(qa); ringB.push_back(qb);
        depA += qa.z; depB += qb.z;
    }
    std::vector<ZdogPt> body;
    body.reserve(RING * 2);
    for(int i = 0; i < RING; ++i) { body.push_back(ringA[(size_t) i]); body.push_back(ringB[(size_t) i]); }
    zdog_prim_tone(pr.v, mvp, rgb, 0.94f, 1.06f, 0.80f, c_mid);
    zdog_prim_tone(pr.u, mvp, rgb, 0.94f, 1.06f, 0.80f, c_hi);
    for(int k = 0; k < 3; ++k)
    {
        c_lo[k] = (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[k] * 0.72f));
    }
    float nA[3], nB[3];
    for(int k = 0; k < 3; ++k) { nA[k] = -pr.u[k]; nB[k] = pr.u[k]; }
    unsigned char ca[3], cb[3];
    zdog_prim_tone(nA, mvp, rgb, 0.90f, 1.04f, 0.74f, ca);
    zdog_prim_tone(nB, mvp, rgb, 0.90f, 1.04f, 0.74f, cb);
    bool a_far = depA > depB;
    {
        /* 渚ч潰鏄袱鍦堢偣鐨勫嚫鍖咃紝涓ょ绔洊鏁翠釜閮借惤鍦ㄥ畠閲岄潰 鈥斺€?鍏堢敾杩滅洊鍐嶈渚ч潰鐩栨帀
         * 鏄函娴垂鍍忕礌銆傛墍浠ュ彧鐢讳晶闈?+ 杩戠洊锛氳繎鐩栦寒銆佷晶闈腑锛岃繙杩戞劅杩樺湪銆?*/
        std::vector<ZdogPt> hullBody = body, hullNear = a_far ? ringB : ringA;
        fill(hullBody, c_mid);
        fill(hullNear, a_far ? cb : ca);
    }
    (void) c_hi; (void) c_lo;
    return true;
}

/* 璁℃椂/瀹氫綅鐢ㄧ殑钖勫寘瑁咃細鍙湪 ZCAT_TIME_PRIM 鎵撳紑鏃惰褰曞崟娆″熀鍏冨～鍏呯殑鑰楁椂锛?
 * 瓒呰繃 0.3ms 鐨勬墦涓€鏉★紝鏂逛究鍒ゆ柇鍒板簳鍝被鐗╀綋鐨勫～鍏呭悆鎺変簡甯ф椂闂淬€?*/
static bool zdog_fill_prim(const ZdogPrim &pr, const float mvp[16],
                           int vx, int vy, int vw, int vh, int th,
                           Target &t, const unsigned char rgb[3],
                           std::vector<ZCPoly> *bake = nullptr, int maxfaces = 3)
{
    bool timing = zc_time_on();
    std::chrono::steady_clock::time_point t0;
    if(timing) t0 = std::chrono::steady_clock::now();
    bool ok = zdog_fill_prim_impl(pr, mvp, vx, vy, vw, vh, th, t, rgb, bake, maxfaces);
    if(timing)
    {
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0).count();
        if(ms > 0.30)
        {
            static int s_log = 0;
            if(s_log++ < 120)
                std::fprintf(stderr, "[zcat-primtime] kind=%d faces=%d lu=%.0f lv=%.0f lw=%.0f ms=%.2f ok=%d\n",
                             pr.kind, maxfaces, (double) pr.lu, (double) pr.lv,
                             (double) pr.lw, ms, (int) ok);
        }
    }
    return ok;
}

/* ---- 褰㈢姸瑙ｆ瀽缂撳瓨 ----
 * 涓€涓?draw 鐨?瑙ｆ瀽"缁撴灉锛堝摢浜涗笁瑙掑舰灞炰簬鍚屼竴涓墿浣撱€佹瘡涓墿浣撴嫙鍚堝埌浠€涔堝舰鐘讹級
 * 鍙窡鍑犱綍鏈韩鏈夊叧锛岃窡甯у彿鏃犲叧銆傞潤鐗╋紙鐝婄憵銆佸博鐭炽€佽埞銆佹按钘汇€佸湴闈級姣忓抚閮介噸鏂?
 * 鑱氱被涓€娆℃槸绾氮璐癸細鑱氬嚭鏉ョ殑绨囥€佸垎闈€侀鑹蹭竴妯′竴鏍枫€?
 * 杩欓噷鎶婅В鏋愮粨鏋滄寜"鍑犱綍鎸囩汗"缂撳瓨涓嬫潵锛屾寚绾逛笉鍙樺氨鐩存帴閲嶆斁褰㈢姸锛屽彧鍋氭姇褰卞拰濉厖銆?
 * 锛圸CPoly / ZCShape 鐨勫０鏄庡湪 zdog_fill_prim 涔嬪墠锛屽洜涓虹儤濂界殑鐗囧瓙瑕佸湪閭ｉ噷璁颁笅鏉ャ€傦級 */
static const int ZC_CACHE_N = 96;
static uint64_t g_zc_key[ZC_CACHE_N];
static int g_zc_used[ZC_CACHE_N];
static std::vector<ZCShape> g_zc_shapes[ZC_CACHE_N];
static int g_zc_next = 0;
/* 鍗￠€氭。鐢荤殑鍚屾椂鎶婃垚鍝佸舰鐘惰杩涜繖涓垪琛紙鐢?draw_primitive 鎸夊嚑浣曟寚绾圭紦瀛橈級锛?
 * 涓嬩竴甯у懡涓寚绾瑰氨鐩存帴閲嶆斁锛岀渷鎺夋暣甯х殑鑱氱被銆佸垏鍒嗗拰褰㈢姸鎷熷悎銆?*/
static std::vector<ZCShape> *g_zc_out = nullptr;

static bool zdog_cache_get(uint64_t key, std::vector<ZCShape> **out)
{
    for(int i = 0; i < g_zc_next && i < ZC_CACHE_N; ++i)
        if(g_zc_used[i] && g_zc_key[i] == key) { *out = &g_zc_shapes[i]; return true; }
    return false;
}

static void zdog_cache_put(uint64_t key, const std::vector<ZCShape> &shapes)
{
    int slot;
    if(g_zc_next < ZC_CACHE_N) slot = g_zc_next++;
    else slot = (int) (key % ZC_CACHE_N);       /* 婊′簡灏辨寜鎸囩汗鏁ｅ垪瑕嗙洊涓€涓?*/
    g_zc_key[slot] = key;
    g_zc_used[slot] = 1;
    g_zc_shapes[slot] = shapes;
}

static void zdog_cache_replay(Target &t, std::vector<ZCShape> &shapes)
{
    for(ZCShape &s : shapes)
    {
        if(s.kind == 3)
        {
            for(ZCPoly &pl : s.polys)
            {
                std::vector<ZdogPt> copy = pl.p;
                zdog_fill_hull(copy, pl.rgb, t, 0.30f);
            }
            continue;
        }
        std::vector<ZdogPt> copy = s.pts;
        if(s.kind == 0)      zdog_fill_blob(copy, s.rgb, t, s.dep);
        else if(s.kind == 2) zdog_fill_hull(copy, s.rgb, t, 0.30f);
        else                 zdog_fill_hull_facet(copy, s.rgb, t);
    }
}

/* 娌℃湁绾圭悊鐨?draw锛岄鑹插父甯告潵鑷《鐐瑰睘鎬э紙WebGL lesson 閭ｇ a_color锛夛紝
 * uniform 閲屽彧鏈変竴涓笉鐩稿叧鐨勫崰浣嶈壊銆傚彇椤剁偣鑹插钩鍧囷紝鎷夸笉鍒版墠閫€鍥?uniform銆?*/
static bool zdog_vertex_color(const ZProgram &p, const std::vector<GLuint> &indices,
                              unsigned char out[3])
{
    GLuint ca = 0xFFFFFFFFu;
    for(const ZActiveAttrib &a : active_attribs(p))
    {
        /* 灞炴€у悕澶у皬鍐欎笉缁熶竴锛歛_color / a_vertexColor / vertexColor 閮界畻銆?*/
        std::string ln = a.name;
        for(char &ch : ln) ch = (char) std::tolower((unsigned char) ch);
        if(ln.find("color") != std::string::npos)
        {
            ca = (GLuint) a.location;
            break;
        }
    }
    if(ca == 0xFFFFFFFFu || !attrib_enabled(ca) || indices.empty()) return false;
    double s[3] = {0.0, 0.0, 0.0};
    long n = 0;
    for(size_t i = 0; i < indices.size(); ++i)
    {
        float v[4] = {0, 0, 0, 0};
        read_attrib(ca, (int) indices[i], v);
        for(int c = 0; c < 3; ++c) s[c] += v[c];
        ++n;
    }
    if(n <= 0) return false;
    for(int c = 0; c < 3; ++c) s[c] /= (double) n;
    /* ubyte 灞炴€х粰鐨勬槸 0..255锛宖loat 灞炴€х粰 0..1锛屾寜澶у皬鍖哄垎銆?*/
    double mx = std::max(s[0], std::max(s[1], s[2]));
    double k = mx <= 1.5 ? 255.0 : 1.0;
    for(int c = 0; c < 3; ++c)
        out[c] = (unsigned char) std::max(0.0, std::min(255.0, s[c] * k));
    return true;
}

/* ===== 鐗╀綋绌洪棿鍒嗘锛圸dog 鍖栫殑绗竴娈碉級 =====
 * 浠ュ墠鎸?灞忓箷涓婁笁瑙掑舰璐ㄥ績绂诲緱杩?鏉ュ垎绨囷細闀滃ご涓€鍔紝鍚屼竴鍧楃煶澶村氨琚垏鎴愪笉鍚岀殑鍧楋紝
 * 鍧楀舰姣忓抚鎹竴娆★紝鐢婚潰澶╃劧纰庛€傝繖閲屾敼鎴愭寜**绱㈠紩缂撳啿**鍒よ繛閫氾細
 *   绱㈠紩鐩稿悓鐨勯《鐐瑰氨鏄悓涓€涓《鐐?鈫?鍏辫竟鐨勪笁瑙掑舰蹇呯劧鍚屽睘涓€涓?mesh 閮ㄤ欢銆?
 *   骞舵煡闆嗕竴璺戯紝"涓€鏉￠奔"灏辨槸涓€涓墿浣擄紝楸奸硩銆佺溂鐫涖€佸熬宸磋窡韬綋鐒婂湪涓€璧枫€?
 *
 * 鐢ㄧ储寮曡€屼笉鏄綅缃紝鏄洜涓轰笁瑙掓槸鎶芥牱杩囩殑锛圴SMP锛夛細鎶芥牱鍚庣殑涓夎浜掔浉涓嶅啀鍏辫竟锛?
 * 闈犲睆骞曟垨浣嶇疆閮藉垽涓嶅嚭杩為€氾紱绱㈠紩缂撳啿鏄畬鏁寸殑锛岃窡鎶芥牱鏃犲叧锛屼篃涓嶇敤璇讳换浣曞睘鎬э紝
 * 鍙姳涓€娆℃帓搴忥紝甯х巼涓婃病鏈夐澶栦唬浠枫€?
 *
 * 杩欓噷**涓?*鎸変簩闈㈣缁х画鍒囷細Zdog 鐨勮瑷€鏄?涓€涓墿浣撲竴涓舰鐘?锛岄奔槌嶅拰楸艰韩宸?60掳
 * 涔熻繕鏄竴鏉￠奔銆傜湡瑕佸垏鍙湁涓€绉嶆儏鍐?鈥斺€?涓€鍧楃殑灞忓箷璺ㄥ害瓒呰繃 420px锛屼竴涓嚫褰㈢姸鎸?
 * 涓嶄綇锛岄偅鏃朵氦缁欑粯鍒剁娌块暱杞翠簩鍒嗐€?*/
static void zdog_seg_index(const std::vector<GLuint> &indices, int ntris, std::vector<int> &comp)
{
    comp.resize((size_t) std::max(0, ntris));
    for(int i = 0; i < ntris; ++i) comp[(size_t) i] = i;
    if(ntris < 2) return;
    struct E { unsigned int a, b; int tri; };
    std::vector<E> es;
    es.reserve((size_t) ntris * 3);
    for(int t = 0; t < ntris; ++t)
    {
        const GLuint *v = &indices[(size_t) t * 3];
        for(int k = 0; k < 3; ++k)
        {
            unsigned int a = (unsigned int) v[k], b = (unsigned int) v[(k + 1) % 3];
            if(a == b) continue;
            if(a > b) std::swap(a, b);
            E e; e.a = a; e.b = b; e.tri = t;
            es.push_back(e);
        }
    }
    std::sort(es.begin(), es.end(), [](const E &x, const E &y) {
        if(x.a != y.a) return x.a < y.a;
        return x.b < y.b;
    });
    auto root = [&](int a) {
        while(comp[(size_t) a] != a) { comp[(size_t) a] = comp[(size_t) comp[(size_t) a]]; a = comp[(size_t) a]; }
        return a;
    };
    for(size_t i = 0; i + 1 < es.size(); ++i)
    {
        if(es[i].a != es[i + 1].a || es[i].b != es[i + 1].b) continue;
        int t0 = es[i].tri, t1 = es[i + 1].tri;
        if(t0 == t1) continue;
        int ra = root(t0), rb = root(t1);
        if(ra != rb) comp[(size_t) ra] = rb;
    }
    for(int i = 0; i < ntris; ++i) comp[(size_t) i] = root(i);
}

/* 浣嶇疆鐒婃帴鐗堬細缁欐病鏈夊叡浜储寮曠殑 draw锛坣on-indexed锛屾瘡涓笁瑙掕嚜甯︿笁涓《鐐癸級鐢ㄣ€?
 * 鍙湪绱㈠紩鍒よ繛閫氬け璐ユ椂鍏滃簳锛岃緭鍏ユ槸鎶芥牱鍚庣殑涓夎锛屾墍浠ュ宸寜鐗╀綋灏哄害鍙栥€?*/
struct ZcSegVert { int q[3]; int tri, corner; };
struct ZcSegEdge { int a, b; int tri; };

static void zdog_seg_objects(const std::vector<ZdogTri> &tris, std::vector<int> &lab)
{
    size_t n = tris.size();
    lab.resize(n);
    for(size_t i = 0; i < n; ++i) lab[i] = (int) i;
    if(n < 2) return;

    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
    for(const ZdogTri &tr : tris)
        for(int k = 0; k < 3; ++k)
        {
            mn[0] = std::min(mn[0], tr.o[k].x); mx[0] = std::max(mx[0], tr.o[k].x);
            mn[1] = std::min(mn[1], tr.o[k].y); mx[1] = std::max(mx[1], tr.o[k].y);
            mn[2] = std::min(mn[2], tr.o[k].z); mx[2] = std::max(mx[2], tr.o[k].z);
        }
    float ext = std::max(mx[0] - mn[0], std::max(mx[1] - mn[1], mx[2] - mn[2]));
    if(!(ext > 1e-9f)) return;
    float eps = ext * 1e-4f;

    std::vector<ZcSegVert> verts;
    verts.reserve(n * 3);
    for(size_t i = 0; i < n; ++i)
        for(int k = 0; k < 3; ++k)
        {
            ZcSegVert v;
            v.tri = (int) i; v.corner = k;
            v.q[0] = (int) std::floor((tris[i].o[k].x - mn[0]) / eps + 0.5f);
            v.q[1] = (int) std::floor((tris[i].o[k].y - mn[1]) / eps + 0.5f);
            v.q[2] = (int) std::floor((tris[i].o[k].z - mn[2]) / eps + 0.5f);
            verts.push_back(v);
        }
    std::sort(verts.begin(), verts.end(), [](const ZcSegVert &a, const ZcSegVert &b) {
        if(a.q[0] != b.q[0]) return a.q[0] < b.q[0];
        if(a.q[1] != b.q[1]) return a.q[1] < b.q[1];
        return a.q[2] < b.q[2];
    });
    std::vector<int> cvid(n * 3, 0);
    int next_id = 0;
    for(size_t i = 0; i < verts.size(); ++i)
    {
        if(i && (verts[i].q[0] != verts[i - 1].q[0] || verts[i].q[1] != verts[i - 1].q[1] ||
                 verts[i].q[2] != verts[i - 1].q[2]))
            ++next_id;
        cvid[(size_t) verts[i].tri * 3 + (size_t) verts[i].corner] = next_id;
    }

    std::vector<ZcSegEdge> edges;
    edges.reserve(n * 3);
    for(size_t i = 0; i < n; ++i)
        for(int k = 0; k < 3; ++k)
        {
            int a = cvid[i * 3 + (size_t) k];
            int b = cvid[i * 3 + (size_t) ((k + 1) % 3)];
            if(a == b) continue;
            ZcSegEdge e;
            e.a = std::min(a, b); e.b = std::max(a, b); e.tri = (int) i;
            edges.push_back(e);
        }
    std::sort(edges.begin(), edges.end(), [](const ZcSegEdge &a, const ZcSegEdge &b) {
        if(a.a != b.a) return a.a < b.a;
        return a.b < b.b;
    });

    auto find_root = [&](int a) {
        while(lab[a] != a) { lab[a] = lab[lab[a]]; a = lab[a]; }
        return a;
    };
    int pair_cnt = 0;
    for(size_t i = 0; i + 1 < edges.size(); ++i)
    {
        if(edges[i].a != edges[i + 1].a || edges[i].b != edges[i + 1].b) continue;
        int t0 = edges[i].tri, t1 = edges[i + 1].tri;
        if(t0 == t1) continue;
        ++pair_cnt;
        int ra = find_root(t0), rb = find_root(t1);
        if(ra != rb) lab[ra] = rb;
    }
    for(size_t i = 0; i < n; ++i) lab[i] = find_root((int) i);
    if(env_flag_on("ZCAT_DEBUG_SEG"))
    {
        int parts = 0;
        for(size_t i = 0; i < n; ++i) if(lab[i] == (int) i) ++parts;
        std::fprintf(stderr, "[zcat-seg-dbg] tris=%zu weld_verts=%d pair=%d parts=%d\n",
                     n, next_id + 1, pair_cnt, parts);
    }
}

/* Zdog 褰㈢姸灞傦細鎶婁竴绨囧睆骞曠偣鎷熷悎鎴愪竴涓き鍦嗭紙蹇呰鏃剁粏闀挎垚鑳跺泭鎰燂級锛屾暣鍧楀钩娑傘€?
 * 杩欐槸"鎵€鏈?GLES draw 閮介檷鎴?Zdog 寮忚壊鍧?鐨勮惤鐐癸細涓嶈拷鍑犱綍缁嗚妭锛屽彧瑕佷綅缃€?
 * 澶у皬銆佹湞鍚戙€佽壊鐩稿ぇ鑷村锛屼竴鍧楄壊灏卞銆傛き鍦嗘槸瑙ｆ瀽褰㈢姸锛岃竟缂樼敤璺濈鍦哄仛杞竟锛?
 * 姣旈€愪笁瑙掑舰鍏夋爡鏇寸渷鈥斺€斾竴涓墿浣撲竴娆″～鍏呫€?*/
/* 鐢诲绠楁硶鐨勫潡闃熷垪锛氬嚑浣曠畻濂藉悗鍏堝叆闃燂紝甯ф湯鎸夋繁搴︿粠杩滃埌杩戠粺涓€濉厖銆?
 * 瀹冩垚绔嬬殑鍓嶆彁鏄?鏁村抚鎵€鏈?draw 閮借蛋妞渾鍧? 鈥斺€?鍙杩樻湁涓夎褰㈠湪鐢伙紝鍧楃殑鎺掑簭灏?
 * 绠′笉浣忓畠鍜屼笁瑙掔墿浣撶殑鍓嶅悗鍏崇郴锛圸CAT_ZDOG_NODEPTH 鍗曠嫭鎵撳紑鏃堕偅鏉¤疮绌垮叏灞忕殑
 * 娴呰壊妯甫灏辨槸杩欎箞鏉ョ殑锛夈€傛墍浠ヨ繖鏉¤矾寰勫悓鏃跺己鍒跺叧鎺夐奔鍒嗘敮銆?*/
struct ZBlobRec
{
    Target t;
    float cx, cy, a, b, ca, sa;
    unsigned short dep;
    unsigned char rgb[3];
};
static std::vector<ZBlobRec> g_defer_q;

static bool zdog_defer_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0) v = env_flag_on("ZCAT_ZDOG_DEFER") ? 1 : 0;
    return v == 1;
}

/* 璇箟鍩哄厓妯″紡锛歞raw 绾у埆鍒や竴娆＄被鍒紝闀挎柟浣撴寜 6 闈㈢敾銆佸叾浣欎粛璧版き鍦嗗潡銆?*/
static bool zdog_prim_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0) v = env_flag_on("ZCAT_ZDOG_PRIM") ? 1 : 0;
    return v == 1;
}

/* 褰㈢姸鏃忓垽瀹氾紙鏂逛綋 / 鍦嗘煴 / 鍦嗛敟 / 鐞冿級榛樿寮€锛沍CAT_ZDOG_SOLID=0 閫€鍥炰竴鍒€鍒嗛潰銆?*/
static bool zdog_solid_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("ZCAT_ZDOG_SOLID");
        v = (e && e[0] == '0') ? 0 : 1;
    }
    return v == 1;
}

/* 閫氱敤鎷嗚В鍣細娌夸富杞存妸鐐归泦鍒嗘锛屾瘡娈典竴涓舰鐘躲€?
 * 榛樿寮€ 鈥斺€?瀹炴祴姣斿睆骞曠綉鏍煎垎绨囨洿蹇紙灏忓潡浜掔浉閲嶅彔灏戯級涓旈儴浠惰兘鍒嗗紑銆?
 * ZCAT_ZDOG_DECOMP=0 閫€鍥炴棫鐨勭綉鏍煎垎绨囥€?*/
static bool zdog_decomp_mode()
{
    if(!ZCAT_LEGACY_ZDOG) return false;
    static int v = -1;
    if(v < 0)
    {
        const char *e = std::getenv("ZCAT_ZDOG_DECOMP");
        v = e ? (env_flag_on("ZCAT_ZDOG_DECOMP") ? 1 : 0) : 1;
    }
    return v == 1;
}

/* 妞渾鍏夋爡鏍稿績锛氬嵆鏃惰矾寰勫拰寤惰繜闃熷垪鍏辩敤銆俿kip_depth = true 鏃朵笉鍐嶉€愬儚绱犳瘮 z锛?
 * 鍥犱负璋冪敤鏂癸紙甯ф湯鎺掑簭锛夊凡缁忎繚璇佺敾搴忓氨鏄繁搴﹀簭銆?*/
static void zdog_raster_ellipse(Target &t, float cx, float cy, float a, float b,
                                float ca, float sa, const unsigned char rgb[3],
                                unsigned short depth, bool skip_depth);
static void zdog_fill_sphere(Target &t, float cx, float cy, float a, float b,
                             float ca, float sa, const unsigned char rgb[3],
                             unsigned short depth);

static void zdog_fill_blob(std::vector<ZdogPt> &pts, const unsigned char rgb[3],
                           Target &t, unsigned short depth)
{
    int n = (int) pts.size();
    if(n < 3) return;
    double mx = 0.0, my = 0.0;
    for(const ZdogPt &p : pts) { mx += p.x; my += p.y; }
    mx /= (double) n; my /= (double) n;
    /* 灞忓箷绌洪棿浜岄樁鐭?鈫?涓昏酱/鐭酱锛屼笉鐢ㄧ湡鐨勬眰鐗瑰緛鍚戦噺锛岄棴寮忚В灏卞銆?*/
    double sxx = 0.0, sxy = 0.0, syy = 0.0;
    for(const ZdogPt &p : pts)
    {
        double dx = p.x - mx, dy = p.y - my;
        sxx += dx * dx; sxy += dx * dy; syy += dy * dy;
    }
    sxx /= (double) n; sxy /= (double) n; syy /= (double) n;
    double tr = sxx + syy;
    double det = sxx * syy - sxy * sxy;
    double disc = std::sqrt(std::max(0.0, tr * tr * 0.25 - det));
    double l1 = tr * 0.5 + disc;
    double l2 = std::max(0.0, tr * 0.5 - disc);
    double theta = 0.5 * std::atan2(2.0 * sxy, sxx - syy);
    /* 鐐硅惤鍦ㄧ墿浣撹〃闈㈣€屼笉鏄疄蹇冨唴閮紝鍗婅酱鍙?2.2蟽 鎵嶆妸杞粨鍖呬綇銆?*/
    float a = (float) (2.2 * std::sqrt(std::max(0.0, l1)));
    float b = (float) (2.2 * std::sqrt(std::max(0.0, l2)));
    if(a < 1.0f) a = 1.0f;
    if(b < 0.8f) b = 0.8f;
    /* 鏋佸皬绨囷紙楸肩溂銆佸厜鐐广€佺灞戯級缁熶竴鎴愮瓑鍗婂緞鐨勫渾鐐癸細4~5 px 鐨勬墎妞渾鏀惧ぇ鍚庡氨鏄釜鏂瑰潡銆?*/
    if(a < 6.0f && b < 6.0f)
    {
        float r = std::max(a, b);
        a = r; b = r;
    }
    float lim = (float) std::min(t.width, t.height) * 0.45f;
    if(a > lim) a = lim;
    if(b > lim) b = lim;
    float ca = (float) std::cos(theta), sa = (float) std::sin(theta);
    float cx = (float) mx, cy = (float) my;
    /* 绨囬噷鐨勭偣鍒嗗竷寰€寰€姣?2.2蟽 绐勶紙缁嗘潌銆佹鏉嗚繖绫伙級锛屼笉鎸夊疄闄呰法搴︽敹鍥炲氨浼氱硦鎴愪竴澶у洟銆?*/
    float umax = 0.0f, vmax = 0.0f;
    for(const ZdogPt &p : pts)
    {
        float dx = (float) p.x - cx, dy = (float) p.y - cy;
        float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
        umax = std::max(umax, std::fabs(u));
        vmax = std::max(vmax, std::fabs(v));
    }
    if(umax > 0.0f) a = std::min(a, umax + 1.0f);
    if(vmax > 0.0f) b = std::min(b, vmax + 0.6f);
    /* 鐩搁偦绨囩殑妞渾鍚勫鎵?1.5 鍍忕礌浜掔浉鍜悎锛屽潡涓庡潡涔嬮棿涓嶅啀婕忓嚭鑳屾櫙鑹诧紙鏀惧ぇ鍚庣殑閭ｅ湀浜潚杈癸級銆?*/
    float a0 = a, b0 = b;
    a += 3.0f;
    b += 3.0f;
    /* 鍦嗗害濂界殑澶х皣鎸?鐞?鏉ョ敾锛氱悆闈笂鎵撲竴鐩忓钩琛屽厜锛岄珮鍏夊亸宸︿笂銆佽创杈规敹鏆椼€?
     * 鎵佹き鍦嗭紙楸艰韩銆佸湴闈€佺粏鏉嗭級浠嶈蛋骞虫秱锛岄暱鏉＄墿浣撲笂甯︽槑鏆楀弽鑰屽儚濉戞枡銆?*/
    /* 姣忎釜绨囬兘鎸?妞悆"鎵撳厜锛氬渾绨?鐞冦€佹墎绨?妞悆/鍦嗘煴渚ч潰锛屾硶绾跨敤 (u,v,sqrt(1-u虏-v虏))锛?
     * 瑙傛劅绋冲畾锛堜笉浼氬嚭鐜板悓涓€椤甸噷鏈夌殑鐞冩湁鏄庢殫銆佹湁鐨勬墎鎴愬鏂欐澘锛夈€?*/
    bool use_shade = std::getenv("ZCAT_ZDOG_NOSPHERE") == nullptr && !zdog_defer_mode() &&
                     !zdog_cartoon_mode() &&
                     a0 >= 12.0f && std::min(a0, b0) >= 0.35f * std::max(a0, b0);
    if(use_shade)
    {
        if(env_flag_on("ZCAT_DEBUG_SPHERE"))
        {
            static int sph_log = 0;
            if(sph_log++ < 40)
                std::fprintf(stderr, "[zcat-sphere] a=%.1f b=%.1f tri=%d rgb=%d,%d,%d\n",
                             a0, b0, n / 3, rgb[0], rgb[1], rgb[2]);
        }
        zdog_fill_sphere(t, cx, cy, a, b, ca, sa, rgb, depth);
        return;
    }
    /* 鐢诲绠楁硶锛氬嚑浣曠畻濂藉悗鍏堝叆闃燂紝甯ф湯鎸夋繁搴︿粠杩滃埌杩戠粺涓€濉€?*/
    if(zdog_defer_mode())
    {
        if(g_defer_q.size() > 8192) g_defer_q.clear();   /* 鏌愬抚娌?flush 鏃剁殑鍏滃簳 */
        ZBlobRec r;
        r.t = t;
        r.cx = cx; r.cy = cy; r.a = a; r.b = b; r.ca = ca; r.sa = sa;
        r.dep = depth;
        r.rgb[0] = rgb[0]; r.rgb[1] = rgb[1]; r.rgb[2] = rgb[2];
        g_defer_q.push_back(r);
        return;
    }
    /* 鍗￠€氭。鐨勫渾鍧椾繚鎸佸崟鑹插钩娑傦細鍙犱竴灞傚亸绉荤殑浜潰鍦嗙墖浼氬彉鎴?鐢滅敎鍦?
     * 锛堟殫杈圭粫涓€鍦堬級锛屼竴缇ゆ尐鐫€鐨勭悆绔嬪埢璇绘垚涓€鍫嗙敎鐢滃湀銆傜悆鐨勬槑鏆椾氦缁?
     * 鍩哄厓璺緞鐨勪笁妗ｈ壊锛岃繖閲屼笉鍐嶅彔绗簩鐗囥€?*/
    zdog_raster_ellipse(t, cx, cy, a, b, ca, sa, rgb, depth, false);
}

static void zdog_raster_ellipse(Target &t, float cx, float cy, float a, float b,
                                float ca, float sa, const unsigned char rgb[3],
                                unsigned short depth, bool skip_depth)
{
    /* 鏃嬭浆妞渾鐨勮酱瀵归綈鍖呭洿鐩?*/
    float ea = std::sqrt(a * a * ca * ca + b * b * sa * sa);
    float eb = std::sqrt(a * a * sa * sa + b * b * ca * ca);
    int y0 = std::max(0, (int) std::floor(cy - eb));
    int y1 = std::min(t.height - 1, (int) std::ceil(cy + eb));
    int x0 = std::max(0, (int) std::floor(cx - ea));
    int x1 = std::min(t.width - 1, (int) std::ceil(cx + ea));
    if(y0 > y1 || x0 > x1) return;
    size_t cn = (size_t) t.width * (size_t) t.height;
    if(g_ctx.lit_depth.size() != cn) { g_ctx.lit_depth.assign(cn, 0xffffu); g_hiz_dirty = true; }
    unsigned char *covp = (g_ctx.cov_acc.size() == cn) ? g_ctx.cov_acc.data() : nullptr;
    /* 瑙ｆ瀽鎶楅敮榻匡細鎶婂綊涓€鍖栬窛绂绘崲绠楁垚"鍒拌竟鐣岀殑鍍忕礌璺濈"銆?
     * 鏃у啓娉?soft 闅忕皣灏哄琚帇鎴愬父鏁帮紝澶ц壊鍧楃殑杈瑰氨鎴愪簡鍗佸嚑鍍忕礌瀹界殑绯婅竟銆佸皬鍧楀張纭垚闃舵锛?
     * 鎹㈢畻鎴愬儚绱犺窛绂诲悗锛屼换浣曞昂瀵哥殑妞渾杈圭晫閮藉彧鏈夌害 1px 杩囨浮锛屽拰鐭㈤噺濉厖涓€涓噺绾с€?*/
    float rref = std::sqrt(std::max(0.36f, a * b));
    /* 鍐呭眰鏀规垚"閫愯瑙ｆ瀽姹傝法搴?锛氭き鍦嗙殑闅愬紡鏂圭▼鍦ㄥ浐瀹氬睆骞曡涓婃槸涓€鏉″叧浜?x 鐨勪簩娆℃柟绋嬶紝
     * 瑙ｅ嚭鏉ョ殑鍖洪棿鍐呴儴鏁存 cov = 1锛屽彧鏈変袱绔悇绾?1px 闇€瑕佺湡绠楄窛绂诲満銆?
     * 閫愬儚绱?sqrt 鐨勫啓娉曞湪 2D-only SoC 涓婂氨鏄函娴垂 鈥斺€?涓€甯у嚑鍗冧竾鍍忕礌 脳 涓€娆?sqrt銆?*/
    /* 閫愬儚绱犳繁搴︽祴璇曞繀椤荤暀锛氱皣鍦ㄥ悇鑷?draw 鍐呴儴鏄寜娣卞害鎺掑簭鐨勶紝浣嗚法 draw 浠嶆寜椤甸潰鐨?
     * 璋冪敤椤哄簭璧帮紝鍑虹幇"鏅氱敾鐨勮繙鐗╀綋"鏃讹紙aquarium 搴曢儴閭ｆ潯娴呰壊妯甫锛夋病鏈夋繁搴﹀氨浼氱洊浣?
     * 杩戝鐨勭強鐟氥€傜敾瀹剁畻娉曡矾寰勶紙skip_depth锛夐潬甯ф湯鍏ㄥ眬鎺掑簭鎶婅繖浠朵簨浠庢牴鏈笂瑙ｅ喅鎺夈€?*/
    bool nodepth = skip_depth || std::getenv("ZCAT_ZDOG_NODEPTH") != nullptr;
    float pix2 = (ca * ca) / (a * a) + (sa * sa) / (b * b);
    float dif2 = 1.0f / (a * a) - 1.0f / (b * b);
    if(pix2 < 1e-12f) return;
    /* 瀹炲績鍍忕礌鍐欑殑閮芥槸鍚屼竴涓€硷紝棰勫厛鎵撳寘涓€娆★紝鍐呭眰鍙墿涓€娆?32 浣嶅啓銆?*/
    const uint32_t solid = t.pack(rgb[0], rgb[1], rgb[2], 255);
    const bool opaque_ok = !g_ctx.blend ||
                           (g_ctx.blend_src == GL_SRC_ALPHA &&
                            g_ctx.blend_dst == GL_ONE_MINUS_SRC_ALPHA);
    /* 娣卞害鍑芥暟鏁村抚甯搁噺锛屾妸 switch 鎻愬埌寰幆澶栵紱鍐呭眰鍙暀涓€娆℃瘮杈冦€?*/
    const bool d_test = g_ctx.depth_test && !nodepth;
    const bool d_less = (g_ctx.depth_func == GL_LESS || g_ctx.depth_func == GL_LEQUAL);
    /* 琛岄鍋忕Щ rowbase 鍦ㄨ澶栫畻濂斤紝琛屽唴 put_px 鍙仛 rowoff + x銆?*/
    size_t rowoff = 0;
    auto put_px = [&](int x, int y, float cov)
    {
        (void) y;
        size_t di = rowoff + (size_t) x;
        if(d_test)
        {
            unsigned short old = g_ctx.lit_depth[di];
            if(d_less)
            {
                if(depth > old + 256) return;
            }
            else
            {
                bool pass = false;
                switch(g_ctx.depth_func)
                {
                case GL_NEVER: pass = false; break;
                case GL_LESS: pass = depth <= old + 256; break;
                case GL_EQUAL: pass = (depth > old ? depth - old : old - depth) <= 256; break;
                case GL_LEQUAL: pass = depth <= old + 256; break;
                case GL_NOTEQUAL: pass = depth != old; break;
                case GL_GEQUAL: pass = depth >= old; break;
                default: pass = true; break;
                }
                if(!pass) return;
            }
            if(g_ctx.depth_mask) { g_ctx.lit_depth[di] = depth; g_hiz_dirty = true; }
        }
        if(cov >= 0.995f)
        {
            if(opaque_ok) t.pixels[di] = solid;
            else store_pixel(t, di, (float) rgb[0], (float) rgb[1], (float) rgb[2], 255.0f);
            if(covp) covp[di] = 255;
        }
        else if(covp && covp[di] && cov >= 0.5f)
        {
            /* 宸茶閭诲潡瑕嗙洊杩囩殑鍗婅鐩栧儚绱狅細寮哄埗瀹炲啓锛岀敤鏉ュ牭鍧椾笌鍧椾箣闂寸殑缂濄€?*/
            store_pixel(t, di, (float) rgb[0], (float) rgb[1], (float) rgb[2], 255.0f);
            covp[di] = 255;
        }
        else
        {
            blend_pixel(t, di, rgb, cov);
            if(covp && !covp[di])
                covp[di] = (unsigned char) std::min(255.0f, std::max(1.0f, cov * 255.0f));
        }
    };
    for(int y = y0; y <= y1; ++y)
    {
        rowoff = (size_t) y * (size_t) t.width;
        float dy = (float) y + 0.5f - cy;
        float qq = 2.0f * dy * ca * sa * dif2;
        float rr = dy * dy * ((sa * sa) / (a * a) + (ca * ca) / (b * b)) - 1.0f;
        float disc = qq * qq - 4.0f * pix2 * rr;
        if(disc <= 0.0f) continue;
        float sq = std::sqrt(disc);
        float half = 0.5f / pix2;
        float xc0 = -qq * half;
        float xa = cx + xc0 - sq * half;
        float xb = cx + xc0 + sq * half;
        int ia = std::max(x0, (int) std::floor(xa) - 1);
        int ib = std::min(x1, (int) std::ceil(xb) + 1);
        if(ia > ib) continue;
        int in0 = ia + 2, in1 = ib - 2;      /* 涓棿杩欐暣娈垫槸瀹炲績锛屼笉闇€瑕佽窛绂诲満 */
        for(int x = ia; x <= ib; ++x)
        {
            if(x >= in0 && x <= in1)
            {
                put_px(x, y, 1.0f);
                continue;
            }
            float dx = (float) x + 0.5f - cx;
            float u = dx * ca + dy * sa;
            float v = -dx * sa + dy * ca;
            float q1 = u / a, q2 = v / b;
            float d = std::sqrt(q1 * q1 + q2 * q2);
            float cov = 0.5f + (1.0f - d) * rref;
            if(cov <= 0.0f) continue;
            if(cov > 1.0f) cov = 1.0f;
            put_px(x, y, cov);
        }
    }
}

/* 鐞冮潰濉厖锛氭き鍦嗗唴鐢ㄧ悆闈㈡硶绾挎墦涓€鐩忓浐瀹氭柟鍚戠殑骞宠鍏夛紙宸︿笂鍓嶆柟锛夈€?
 * 鏄庢殫 = Lambert + 璐磋竟鍘嬫殫锛屽啀鍙犱竴娆＄獎楂樺厜锛涘彧瀵瑰畠鐪熺殑鍍忕悆鐨勭皣鐢熸晥锛?
 * 鎵€浠ュ弽澶嶅惊鐜噷鍙湁鍑犳涔樻硶鍜屼竴涓?sqrt锛?D SoC 涓婁篃鎵涘緱浣忋€?*/
static void zdog_fill_sphere(Target &t, float cx, float cy, float a, float b,
                             float ca, float sa, const unsigned char rgb[3],
                             unsigned short depth)
{
    if(!t.pixels) return;
    float ea = std::sqrt(a * a * ca * ca + b * b * sa * sa);
    float eb = std::sqrt(a * a * sa * sa + b * b * ca * ca);
    int y0 = std::max(0, (int) std::floor(cy - eb));
    int y1 = std::min(t.height - 1, (int) std::ceil(cy + eb));
    int x0 = std::max(0, (int) std::floor(cx - ea));
    int x1 = std::min(t.width - 1, (int) std::ceil(cx + ea));
    if(y0 > y1 || x0 > x1) return;
    size_t cn = (size_t) t.width * (size_t) t.height;
    if(g_ctx.lit_depth.size() != cn) { g_ctx.lit_depth.assign(cn, 0xffffu); g_hiz_dirty = true; }
    const bool d_test = g_ctx.depth_test;
    const bool d_less = (g_ctx.depth_func == GL_LESS || g_ctx.depth_func == GL_LEQUAL);
    const float inv_a2 = 1.0f / (a * a);
    const float inv_b2 = 1.0f / (b * b);
    const float pix2 = (ca * ca) * inv_a2 + (sa * sa) * inv_b2;
    const float dif2 = inv_a2 - inv_b2;
    if(pix2 < 1e-12f) return;
    const float rref = std::sqrt(std::max(0.36f, a * b));
    /* 鍏夊悜涓庡崐绋嬪悜閲忥紙杩戜技锛屾湭涓ユ牸褰掍竴锛屽鐢ㄤ笖鐪佹帀涓ゆ sqrt锛夈€?*/
    const float Lx = -0.42f, Ly = -0.50f, Lz = 0.76f;
    const float Hx = -0.30f, Hy = -0.34f, Hz = 0.90f;
    const float br = (float) rgb[0], bg = (float) rgb[1], bb = (float) rgb[2];
    const float out_r2 = 1.0f + rref * 4.0f;
    /* cov 杈惧埌 1.0 鐨勫崐寰勶細0.5 + (1-d)*rref >= 1 鈫?d <= 1 - 0.5/rref */
    float inner_d = 1.0f - 0.5f / std::max(1.0f, rref);
    const float inner_r2 = inner_d * inner_d;
    for(int y = y0; y <= y1; ++y)
    {
        size_t rowoff = (size_t) y * (size_t) t.width;
        float dy = (float) y + 0.5f - cy;
        float qq = 2.0f * dy * ca * sa * dif2;
        float rr = dy * dy * ((sa * sa) * inv_a2 + (ca * ca) * inv_b2) - 1.0f;
        float disc = qq * qq - 4.0f * pix2 * rr;
        if(disc <= 0.0f) continue;
        float sq = std::sqrt(disc);
        float half = 0.5f / pix2;
        float xc0 = -qq * half;
        int ia = std::max(x0, (int) std::floor(cx + xc0 - sq * half) - 1);
        int ib = std::min(x1, (int) std::ceil(cx + xc0 + sq * half) + 1);
        size_t di2 = rowoff + (size_t) ia;
        for(int x = ia; x <= ib; ++x, ++di2)
        {
            float dx = (float) x + 0.5f - cx;
            float u = (dx * ca + dy * sa) / a;
            float v = (-dx * sa + dy * ca) / b;
            float r2 = u * u + v * v;
            if(r2 > out_r2) continue;
            /* 鍙湁璐磋竟閭ｄ袱鍦堝儚绱犺绠楄鐩栫巼锛堜竴娆?sqrt锛夛紝鍐呴儴鐩存帴褰撳疄蹇冿細
             * 涓€甯у嚑鍗佷竾鍍忕礌閲岀渷鎺夌殑姝ｆ槸鏈€璐电殑閭ｆ sqrt銆?*/
            float cov = 1.0f;
            if(r2 > inner_r2)
            {
                float dd = std::sqrt(r2);
                cov = 0.5f + (1.0f - dd) * rref;
                if(cov <= 0.0f) continue;
                if(cov > 1.0f) cov = 1.0f;
            }
            size_t di = di2;
            if(d_test && d_less)
            {
                unsigned short old = g_ctx.lit_depth[di];
                if(depth > old + 256) continue;
                if(g_ctx.depth_mask) { g_ctx.lit_depth[di] = depth; g_hiz_dirty = true; }
            }
            float z = std::sqrt(std::max(0.0f, 1.0f - r2));
            float lam = u * Lx + v * Ly + z * Lz;
            if(lam < 0.0f) lam = 0.0f;
            /* 楂樺厜锛氬鐨勪竴灞傚仛鏌斿厜銆佺獎鐨勪竴灞傚仛浜偣锛屽洓娆¤嚜涔樺噾鍑烘潵锛屾瘮 powf 渚垮疁銆?*/
            float sp = u * Hx + v * Hy + z * Hz;
            if(sp < 0.0f) sp = 0.0f;
            sp *= sp;                       /* ^2  */
            float sp4 = sp * sp;            /* ^4  */
            sp *= sp4;                      /* ^8  */
            sp *= sp;                       /* ^16 */
            sp *= sp;                       /* ^32 */
            float rim = 0.86f + 0.14f * std::min(1.0f, z * 1.7f);
            float sh = (0.55f + 0.52f * lam) * rim;
            float spec = 0.05f * sp4 + 0.46f * sp;
            /* 鍙楀厜鍋忔殩銆佽儗鍏夊亸鍐凤細鐞冭韩涓婁竴鐐圭偣鑹插僵鍒嗙锛屽钩娑傝壊鍧楃珛鍒绘湁浣撶Н銆?*/
            float wr = 0.84f + 0.16f * lam;
            float wb = 1.12f - 0.12f * lam;
            float sr = br * sh * wr + 232.0f * spec;
            float sg = bg * sh + 238.0f * spec;
            float sb = bb * sh * wb + 248.0f * spec;
            unsigned char c[3] = {
                (unsigned char) std::min(255.0f, std::max(0.0f, sr)),
                (unsigned char) std::min(255.0f, std::max(0.0f, sg)),
                (unsigned char) std::min(255.0f, std::max(0.0f, sb))};
            if(cov >= 0.995f) t.pixels[di] = t.pack(c[0], c[1], c[2], 255);
            else blend_pixel(t, di, c, cov);
        }
    }
}

/* 甯ф湯缁熶竴濉厖锛歞ep 瓒婂皬瓒婅繎锛圙L_LESS 璇箟锛夛紝鎵€浠ュぇ鐨勫厛鐢?= 杩滅殑鍏堢敾銆?
 * 鍚屼竴缂撳啿涓婃寜 (dep, y) 绋冲畾鎺掑簭锛岄噸鍙犵殑鍧楅噷杩戠殑鑷劧鍘嬪湪涓婇潰銆?*/
static void zdog_flush_deferred()
{
    if(env_flag_on("ZCAT_ZDOG_DEFER_LOG"))
        std::fprintf(stderr, "[zcat-defer] called q=%zu\n", g_defer_q.size());
    if(g_defer_q.empty()) return;
    auto dq_t0 = std::chrono::steady_clock::now();
    std::vector<ZBlobRec> q;
    q.swap(g_defer_q);
    Target ref = q[0].t;
    std::stable_sort(q.begin(), q.end(),
                     [](const ZBlobRec &x, const ZBlobRec &y)
                     {
                         if(x.dep != y.dep) return x.dep > y.dep;
                         return x.cy < y.cy;
                     });
    size_t drawn = 0;
    for(const ZBlobRec &r : q)
    {
        /* 涓€甯ч噷鍒囪繃 canvas 鐨勫潡涓嶈兘娣峰埌鍚屼竴涓紦鍐蹭笂銆?*/
        if(r.t.pixels != ref.pixels || r.t.width != ref.width || r.t.height != ref.height)
            continue;
        zdog_raster_ellipse(ref, r.cx, r.cy, r.a, r.b, r.ca, r.sa, r.rgb, r.dep, true);
        ++drawn;
    }
    if(env_flag_on("ZCAT_ZDOG_DEFER_LOG"))
    {
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - dq_t0).count();
        std::fprintf(stderr, "[zcat-defer] blocks=%zu drawn=%zu fill=%.1fms\n", q.size(), drawn, ms);
    }
}

/* Zdog 寮忚涔夊熀鍏冿細鎶?鏈変綋绉殑闀挎柟浣?锛堟矇鑸广€佺瀛愩€佺爾鍧楄繖绫伙級鎸?6 涓潰鐢伙紝
 * 鑰屼笉鏄儚闄嶇淮閭ｆ牱鍘嬫垚涓€涓妞渾銆俍dog 鐨勬鏂逛綋鏈潵涔熷氨鏄?6 涓煩褰㈤潰锛?
 * 杩欓噷鐢ㄥ悓鏍风殑闈㈡暟锛屾瘡闈㈡寜娉曠嚎涓庡浐瀹氬厜鍚戠偣绉垎妗ｏ紝淇濇寔"澶ц壊鍧?+ 鏃犳弿杈?銆?*/
static void zdog_draw_box(const float vmin[3], const float vmax[3], const float mvp[16],
                          Target &t, const unsigned char rgb[3])
{
    if(!t.pixels) return;
    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    ZdogPt corner[8];
    for(int i = 0; i < 8; ++i)
    {
        float p[3] = {(i & 1) ? vmax[0] : vmin[0],
                      (i & 2) ? vmax[1] : vmin[1],
                      (i & 4) ? vmax[2] : vmin[2]};
        float cx = mvp[0]*p[0] + mvp[4]*p[1] + mvp[8]*p[2] + mvp[12];
        float cy = mvp[1]*p[0] + mvp[5]*p[1] + mvp[9]*p[2] + mvp[13];
        float cz = mvp[2]*p[0] + mvp[6]*p[1] + mvp[10]*p[2] + mvp[14];
        float cw = mvp[3]*p[0] + mvp[7]*p[1] + mvp[11]*p[2] + mvp[15];
        if(cw <= 1e-5f) return;          /* 鏈夎璺戝埌鐩告満鍚庨潰锛屾暣鐩掓斁寮?*/
        float clip[4] = {cx, cy, cz, cw};
        float nx, ny;
        zdog_ndc(clip, nx, ny);
        corner[i].x = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
        corner[i].y = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
        corner[i].z = cz / cw;
    }
    /* 瑙掔储寮曪細bit0 = x銆乥it1 = y銆乥it2 = z 鏄惁鍙?max銆?*/
    static const int face[6][4] = {
        {1, 3, 7, 5},   /* +x */
        {0, 4, 6, 2},   /* -x */
        {2, 6, 7, 3},   /* +y */
        {0, 1, 5, 4},   /* -y */
        {4, 5, 7, 6},   /* +z */
        {0, 2, 3, 1}    /* -z */};
    static const float nrm[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const float lx = 0.38f, ly = 0.52f, lz = 0.76f;
    for(int f = 0; f < 6; ++f)
    {
        std::vector<ZdogPt> pts(4);
        for(int k = 0; k < 4; ++k) pts[(size_t) k] = corner[face[f][k]];
        float area2 = 0.0f;
        for(int k = 0; k < 4; ++k)
        {
            const ZdogPt &a = pts[(size_t) k];
            const ZdogPt &b = pts[(size_t) ((k + 1) % 4)];
            area2 += a.x * b.y - b.x * a.y;
        }
        /* 灞忓箷 y 鍚戜笅锛?浠庡閮ㄧ湅閫嗘椂閽?鐨勯潰鍦ㄨ繖閲岀殑鏈夊悜闈㈢Н涓鸿礋銆?*/
        if(area2 >= 0.0f) continue;
        float d = nrm[f][0] * lx + nrm[f][1] * ly + nrm[f][2] * lz;
        if(d < 0.0f) d = 0.0f;
        float k2 = 0.72f + 0.28f * d;
        unsigned char c[3] = {
            (unsigned char) std::min(255.0f, std::max(0.0f, (float) rgb[0] * k2)),
            (unsigned char) std::min(255.0f, std::max(0.0f, (float) rgb[1] * k2)),
            (unsigned char) std::min(255.0f, std::max(0.0f, (float) rgb[2] * k2))};
        zdog_fill_hull(pts, c, t, 1.0f);   /* 闈㈢Н涓婇檺鏀惧紑锛氶潰鏈潵灏卞彲鑳芥槸澶у潡 */
    }
}

/* 鍗￠€氭。鐨勪竴绨囨€庝箞鐢伙細鍏堟寜灏哄鎷嗭紝鍐嶆寜褰㈢姸鏃忕敾銆?
 * 鍧楀お澶э紙鏁存潯鐝婄憵绀併€佹暣澹佸博鐭炽€佹暣鏉℃矇鑸瑰苟鎴愪竴绨囷級鏃讹紝娌垮睆骞曢暱杞翠竴鍒嗕负浜屻€?
 * 閫掑綊涓嬪幓 鈥斺€?Zdog 鐨勯娇杞笉鏄竴鏁村潡鍦嗭紝鏄竴榻夸竴榻跨敾鍑烘潵鐨勩€傚垏鎴愬皬鍧椾箣鍚庢瘡鍧?
 * 鑷繁鍒ゅ舰锛堟柟浣?鍦嗘煴/鍦嗛敟锛夛紝缁嗚妭灏变繚浣忎簡锛涘皬鍧椾箣闂翠笉鐣欑紳锛屽洜涓哄垏鐨勬槸鍚屼竴鎵?
 * 涓夎褰紝杈圭晫涓や晶鐢ㄧ殑鏄悇鑷潡閲岀殑骞冲潎鑹诧紙鏄庡害鎺ヨ繎锛岀湅涓嶅嚭鎺ョ紳锛夈€?*/
static void zdog_draw_cartoon_cluster(const std::vector<int> &im, const std::vector<ZdogTri> &tris,
                                      const float mvp[16], int vx, int vy, int vw, int vh,
                                      Target &t, const unsigned char rgb[3], int level)
{
    if(im.empty()) return;
    float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
    for(int ti : im)
    {
        const ZdogTri &tr = tris[(size_t) ti];
        for(int k = 0; k < 3; ++k)
        {
            mnx = std::min(mnx, tr.p[k].x); mxx = std::max(mxx, tr.p[k].x);
            mny = std::min(mny, tr.p[k].y); mxy = std::max(mxy, tr.p[k].y);
        }
    }
    float cw = mxx - mnx, ch = mxy - mny;
    float canv = (float) t.width * (float) t.height;
    double sum_a = 0.0;
    for(int ti : im)
    {
        const ZdogTri &tr = tris[(size_t) ti];
        float e1x = tr.p[1].x - tr.p[0].x, e1y = tr.p[1].y - tr.p[0].y;
        float e2x = tr.p[2].x - tr.p[0].x, e2y = tr.p[2].y - tr.p[0].y;
        sum_a += 0.5 * std::fabs((double) (e1x * e2y - e1y * e2x));
    }
    float cover = (float) (sum_a / ((double) std::max(1.0f, cw) * (double) std::max(1.0f, ch)));
    /* 鏁村睆鐨勮儗鏅澘/姘撮潰/骞曞竷锛氫竴鍧?濉弧"鐨勫ぇ闈€傜綉鏍肩嚎銆侀搧涓濄€佺粏妗呮潌鐨勫寘鍥寸洅涔?
     * 鑳界洊婊℃暣灞忥紝浣嗗畠浠槸绋€鐤忕殑锛岃繖绫诲繀椤荤暀鐫€ 鈥斺€?鎵€浠?澶?杩樺繀椤?鍘?鎵嶄涪銆?*/
    if(cw * ch > 0.75f * canv && cover > 0.45f) return;
    if(cw * ch < 55.0f && im.size() < 6) return;          /* 姘旀场銆佸厜鐐癸細涓嶇敾 */
    /* 420px 涓€妗ｏ細鏇村皬鐨勯棬妲涗細鎶?blob 杩欑被"鏈潵灏辫繛鎴愪竴鐗囩殑鐢熺墿"涔熷垏纰庯紝
     * 鍒囧嚭鏉ョ殑鍧楀郊姝や笉鐣欑紳銆佸悇鑷槸鍑稿寘锛屾暣浣撳弽鑰屾洿纰庛€傚彧鍒囩湡姝ｇ殑澶у潡銆?*/
    if(level > 0 && std::max(cw, ch) > 420.0f && im.size() >= 8)
    {
        bool horiz = cw >= ch;
        float cut = horiz ? (mnx + mxx) * 0.5f : (mny + mxy) * 0.5f;
        std::vector<int> ga, gb;
        ga.reserve(im.size()); gb.reserve(im.size());
        for(int ti : im)
        {
            const ZdogTri &tr = tris[(size_t) ti];
            float ax = (tr.p[0].x + tr.p[1].x + tr.p[2].x) / 3.0f;
            float ay = (tr.p[0].y + tr.p[1].y + tr.p[2].y) / 3.0f;
            if(horiz ? (ax < cut) : (ay < cut)) ga.push_back(ti);
            else gb.push_back(ti);
        }
        if(!ga.empty() && !gb.empty())
        {
            /* 鍏堥摵涓€灞傛湰绨囩殑杞粨搴曪細涓夎褰㈡槸鎸?VSMP 鎶芥牱杩囩殑锛屽瓙鍧楀悇鑷殑鍑稿寘
             * 閾轰笉婊℃暣绨囷紝鍧椾笌鍧椾箣闂翠細闇插嚭缂濋殭锛坆lob 浜庢槸琚挄鎴愪竴鍫嗙鍧楋級銆?
             * 搴曡壊灏辩敤鏈皣鑷繁鐨勯鑹诧紝瀛愬潡鐢讳笂鍘讳互鍚庤繖灞傚彧鍦ㄧ紳闅欏闇插嚭鏉ャ€?*/
            unsigned char bc[3] = {rgb[0], rgb[1], rgb[2]};
            std::vector<ZdogPt> hull;
            hull.reserve(im.size() * 3);
            for(int ti : im)
            {
                const ZdogTri &tr = tris[(size_t) ti];
                for(int k = 0; k < 3; ++k) hull.push_back(tr.p[k]);
            }
            zdog_fill_flat_round(hull, bc, t);
            if(g_zc_out)
            {
                ZCShape cs;
                cs.kind = 1; cs.pts = hull;
                for(int c = 0; c < 3; ++c) cs.rgb[c] = bc[c];
                g_zc_out->push_back(std::move(cs));
            }
            zdog_draw_cartoon_cluster(ga, tris, mvp, vx, vy, vw, vh, t, rgb, level - 1);
            zdog_draw_cartoon_cluster(gb, tris, mvp, vx, vy, vw, vh, t, rgb, level - 1);
            return;
        }
    }
    std::vector<ZdogPt> pts, objs;
    pts.reserve(im.size() * 3);
    objs.reserve(im.size() * 3);
    for(int ti : im)
    {
        const ZdogTri &tr = tris[(size_t) ti];
        for(int k = 0; k < 3; ++k)
        {
            pts.push_back(tr.p[k]);
            objs.push_back(tr.o[k]);
        }
    }
    ZdogPrim pr;
    bool fit = zdog_solid_mode() && zdog_fit_prim(objs, pr);
    /* 娈嬪樊闄嶇骇锛氱‖濂椾笉涓婄殑锛堣繛浣撴湁鏈哄舰鐘躲€佷笉瑙勫垯绀佺煶锛変笉鐢诲熀鍏?鈥斺€?濂楀嚭鏉ユ槸
     * 涓€鎴埅涓嶇浉杩炵殑鏌?鐩掋€傞€€鍥炲渾瑙掕疆寤擄紝褰㈢姸璺熺潃鐪熷疄澶栧舰璧帮紝姘歌繙涓嶉€€鍥為€愪笁瑙掋€?*/
    if(fit && pr.res > 0.30f) fit = false;
    if(std::getenv("ZCAT_ZDOG_KEEPALL"))
    {
        if(zdog_solid_mode()) fit = zdog_fit_prim(objs, pr);
    }
    /* 鏂逛綋杩樻湁涓墠鎻愶細杩欎竴绨囩殑鎶曞奖寰?濉緱婊?锛堜笁瑙掑舰闈㈢Н鍗犲寘鍥寸洅涓€鍗婁互涓婏級銆?
     * 鐝婄憵銆佺鐭炽€佽埞澹宠繖绫绘洸闈綋濉笉婊★紝纭澶栨帴鐩掑氨鎶婄洅閲岀殑绌哄涔熸秱涓婅壊 鈥斺€?
     * 鐢婚潰浜庢槸鍙樻垚鍑犲潡浜掔浉閲嶅彔鐨勫ぇ鏉裤€傚～涓嶆弧鐨勪竴寰嬭蛋杞粨 + 鍒嗛潰銆?*/
    if(fit && pr.kind == 1 && (cover < 0.55f || cw * ch > 0.08f * canv)) pr.kind = 4;
    if(fit && (pr.kind == 2 || pr.kind == 3) && std::getenv("ZCAT_ZDOG_NOCYL")) pr.kind = 4;
    if(std::getenv("ZCAT_DEBUG_PRIM"))
    {
        static int s_pf = 0;
        if(s_pf++ < 80)
            std::fprintf(stderr,
                         "[zcat-primfit] lv=%d tris=%zu fit=%d kind=%d sw=%.0f sh=%.0f\n",
                         level, im.size(), (int) fit, fit ? pr.kind : -1,
                         (double) cw, (double) ch);
    }
    /* 缁嗛暱鐨勬灊骞诧紙鐝婄憵鏋濄€佹按钘汇€佹煴瀛愩€佹鏉嗭級锛氭部涓昏酱鍒囨垚鍑犳锛屽悇娈佃嚜宸卞畾鍗婂緞锛?
     * 鐢诲嚭鏉ュ氨鏄竴涓叉笎缁嗙殑閿?鏌?鈥斺€?Zdog 鐢绘湁鏈虹墿姝ｆ槸"鍙犱竴鎽炲渾鏌?銆?
     * 涓€鏍?300px 楂樼殑鐝婄憵鏋濈缉鎴愪竴涓?300px 鐨勬き鍦嗗彧鑳芥槸绯婄殑锛屽垏鎴愪笁鍥涜妭灏辫兘璇汇€?*/
    if(fit && (pr.kind == 2 || pr.kind == 3) && level > 2 && std::max(cw, ch) > 140.0f)
    {
        float tmin = 1e18f, tmax = -1e18f;
        for(int ti : im)
        {
            const ZdogTri &tr = tris[(size_t) ti];
            float ox = (tr.o[0].x + tr.o[1].x + tr.o[2].x) / 3.0f;
            float oy = (tr.o[0].y + tr.o[1].y + tr.o[2].y) / 3.0f;
            float oz = (tr.o[0].z + tr.o[1].z + tr.o[2].z) / 3.0f;
            float pu = ox * pr.u[0] + oy * pr.u[1] + oz * pr.u[2];
            tmin = std::min(tmin, pu); tmax = std::max(tmax, pu);
        }
        if(tmax - tmin > 1e-6f)
        {
            const int SEGS = 3;
            std::vector<std::vector<int>> sg(SEGS);
            for(int ti : im)
            {
                const ZdogTri &tr = tris[(size_t) ti];
                float ox = (tr.o[0].x + tr.o[1].x + tr.o[2].x) / 3.0f;
                float oy = (tr.o[0].y + tr.o[1].y + tr.o[2].y) / 3.0f;
                float oz = (tr.o[0].z + tr.o[1].z + tr.o[2].z) / 3.0f;
                float pu = ox * pr.u[0] + oy * pr.u[1] + oz * pr.u[2];
                int s = (int) ((pu - tmin) / (tmax - tmin) * (float) SEGS);
                s = std::max(0, std::min(SEGS - 1, s));
                sg[(size_t) s].push_back(ti);
            }
            int nonempty = 0;
            for(int s = 0; s < SEGS; ++s) if(!sg[(size_t) s].empty()) ++nonempty;
            if(nonempty >= 2)
            {
                for(int s = 0; s < SEGS; ++s)
                    zdog_draw_cartoon_cluster(sg[(size_t) s], tris, mvp, vx, vy, vw, vh, t, rgb, level - 1);
                return;
            }
        }
    }
    /* 鍙敾鐪熷垽鍑烘潵鐨勫舰浣擄細1 鏂逛綋銆? 鍦嗘煴銆? 鍦嗛敟銆俴ind 4 鏄?鍒や笉鍑烘潵/澶杽"锛?
     * 浜ょ粰涓嬮潰鐨勮疆寤撳垎闈?鈥斺€?浠ュ墠杩欓噷鍐?>=1 鎶?4 涔熷杩涘渾鏌卞垎鏀紝
     * 浜庢槸钖勬澘琚綋鎴愯秴澶у渾鏌辩敾锛屾棦鎱紙涓€娆?5ms锛夊張绯婃垚涓€鐗囬潚鐏般€?*/
    if(fit && (pr.kind == 1 || pr.kind == 2 || pr.kind == 3))
    {
        /* 灏忕墿浠讹紙涓€鏉￠奔銆佷竴绮掔鐭筹級涓夐潰鍑犱箮閮藉湪鍚屼竴涓儚绱犳牸瀛愰噷锛岀涓夐潰璇讳笉鍑?
         * 浠讳綍褰紝鍙涓€閬嶆壂鎻?鈥斺€?灞忓箷涓婂皬鍒?1500px虏 浠ヤ笅灏卞彧鐢讳袱闈€?*/
        int mf = (cw * ch < 1500.0f) ? 2 : 3;
        if(const char *fce = std::getenv("ZCAT_ZDOG_FC"))
        {
            int v = std::atoi(fce);
            if(v >= 1 && v <= 3) mf = v;
        }
        ZCShape cs;
        cs.kind = 3;
        for(int c = 0; c < 3; ++c) cs.rgb[c] = rgb[c];
        std::vector<ZCPoly> baked;
        if(zdog_fill_prim(pr, mvp, vx, vy, vw, vh, t.height, t, rgb,
                          g_zc_out ? &baked : nullptr, mf))
        {
            if(g_zc_out && !baked.empty())
            {
                cs.polys = std::move(baked);
                g_zc_out->push_back(std::move(cs));
            }
            return;
        }
    }
    /* 姣忓潡鑷繁鐨勬槑搴︼細鍚屼竴鐗囩鐭冲垏鎴愬嚑鍧楀悗鑻ラ鑹插畬鍏ㄤ竴鏍凤紝鍑犲潡浼氭嫾鍥炰竴鍧楀厜婊戝ぇ鏉匡紱
     * 缁欎竴鐐?宸︿笂鍙楀厜"鐨勫钩婊戞搴︼紝鍧椾笌鍧楁墠鍒嗗緱寮€銆傚彧鍔ㄦ槑搴︼紝涓嶅姩鑹茬浉銆?*/
    float ccx = 0.0f, ccy = 0.0f;
    for(const ZdogPt &p : pts) { ccx += p.x; ccy += p.y; }
    if(!pts.empty()) { ccx /= (float) pts.size(); ccy /= (float) pts.size(); }
    float tmod = 1.06f - 0.12f * (0.45f * ccx / (float) std::max(1, t.width) +
                                  0.55f * ccy / (float) std::max(1, t.height));
    tmod = std::max(0.92f, std::min(1.06f, tmod));
    unsigned char trgb[3] = {
        (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[0] * tmod)),
        (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[1] * tmod)),
        (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[2] * tmod))};
    /* 澶у潡钖勬澘锛堟矙鍦般€佸博澹併€佹按闈笅鐨勫钩鏉匡級锛氫竴鏉¤竟閮戒笉璇ユ湁鎶樼棔锛屽惁鍒欒璧锋潵鍍忎竴鍫靛銆?
     * 杩欑灏遍摵涓€鍧楀钩鑹茶疆寤擄紝璁╁畠鐨勮竟鐣岋紙宀╃煶鐨勮疆寤撶嚎锛夎嚜宸卞幓浜や唬褰㈢姸銆?
     * 闂ㄦ鏀惧埌 20% 鐢诲竷锛氫互鍓?6% 灏辨妸涓€鍧楀ぇ绀佺煶涔熷綋鎴?娌欏湴"閾哄钩锛岀鐭充簬鏄案杩滄槸
     * 涓€澶у洟缁胯壊锛涚幇鍦ㄥ彧鏈夌湡姝ｅ崰鎺変簲鍒嗕箣涓€灞忓箷鐨勫簳闈㈡墠璧板钩閾恒€?*/
    if(cw * ch > 0.12f * canv || (cw * ch > 0.06f * canv &&
                                  (mny + mxy) * 0.5f > 0.52f * (float) t.height))
    {
        /* 鑰屼笖杩欑被澶у潡瑕?褰掑埌鑳屾櫙鍚屼竴鏃忚壊"锛氭捣搴曟湰鏉ユ槸涓€鏁寸墖锛屽満鏅噷琚媶鎴?
         * 鍑犲潡绀佺煶浠ュ悗濡傛灉涓€涓潚銆佷竴涓豢銆佷竴涓锛岀敾闈㈢珛鍒绘暎銆傜粺涓€鍒颁竴涓綆楗卞拰
         * 鐨勫喎鑹?+ 鍗曚竴鏄庡害锛屽嚑鍧楁嫾璧锋潵鎵嶅儚涓€鏁寸墖搴曪紱涓婇潰鐨勭孩鐝婄憵銆侀奔鎵嶈烦寰楀嚭鏉ャ€?*/
        unsigned char gc[3];
        zdog_hsv_rgb(zdog_bg_hue(), 0.20f, 0.44f, gc);
        zdog_fill_flat_round(pts, gc, t);
        if(g_zc_out)
        {
            ZCShape cs;
            cs.kind = 1; cs.pts = pts;
            for(int c = 0; c < 3; ++c) cs.rgb[c] = gc[c];
            g_zc_out->push_back(std::move(cs));
        }
        return;
    }
    bool round = std::min(cw, ch) >= 0.62f * std::max(cw, ch) && std::min(cw, ch) >= 7.0f;
    if(fit && pr.kind == 0 && !std::getenv("ZCAT_ZDOG_NOROUND")) round = true;
    /* 澶у潡涓嶇敾鍦嗐€備竴鍧?300px 鐨勭鐭冲垽鎴?鐞?鍐嶇敾涓€涓き鍦嗭紝灏辨槸鎶婃暣鍧楃鐭崇硦鎴愪竴涓?
     * 澶у渾楗?鈥斺€?杩欐鏄敤鎴疯鐨?缁嗚妭涓€濉岀硦娑?銆傚渾鍙暀缁欑湡姝ｅ皬鐨勪笢瑗匡紙楸艰韩銆?
     * 姘旀场銆佸皬鐭冲瓙锛夛紱澶х殑璧颁笅闈㈢殑鎶橀潰锛岃〃闈㈡墠鏈夋湞鍚戜笂鐨勫樊鍒€?*/
    if(round && cw * ch > 12000.0f) round = false;
    if(round)
    {
        zdog_fill_blob(pts, trgb, t, 0);
        if(g_zc_out)
        {
            ZCShape cs;
            cs.kind = 0; cs.pts = pts; cs.dep = 0;
            for(int c = 0; c < 3; ++c) cs.rgb[c] = trgb[c];
            g_zc_out->push_back(std::move(cs));
        }
        return;
    }
    /* 鏈矾锛氫竴鍧楀疄蹇冭疆寤?+ 涓€閬撹蒋鎶樼棔銆傚彧鏈変袱涓壊闃?鈥斺€?澶氱殑鎶橀潰浼氬彉鎴愮涓夎锛?
     * 鐢婚潰绔嬪埢"鑴?锛沍dog 鐨勫舰浣撲粠鏉ュ氨鏄?涓€鍧楄壊 + 涓€閬撴殫闈?杩欎箞灏戠殑绗旀暟銆?*/
    zdog_fill_hull_facet(pts, trgb, t);
    if(g_zc_out)
    {
        ZCShape cs;
        cs.kind = 1; cs.pts = pts;
        for(int c = 0; c < 3; ++c) cs.rgb[c] = trgb[c];
        g_zc_out->push_back(std::move(cs));
    }
}

static void zdog_fill_vgradient(Target &t, const float base[4])
{
    if(!t.pixels) return;
    /* 涓婃繁涓嬫祬锛氱敤鍦烘櫙鑷繁鐨?clear color 娲剧敓锛屼换浣曢〉闈㈤兘寰楀埌鈥滄湁姘翠綋鎰熲€濈殑搴曪紝
     * 鍙堜笉寮曞叆棰濆绾圭悊鎴栧満鏅浉鍏崇殑璋冭壊琛ㄣ€?
     * 涓€甯?1024虏 灏辨槸 100 涓囧儚绱狅紝閫愬儚绱犺蛋 store_pixel锛? 娆℃诞鐐瑰す鍙?+ pack锛夊湪
     * 杩欎竴灞傚氨鑳藉悆鎺夊崄鍑犳绉掞紱鑰屾暣琛岄鑹插叾瀹炲彧璺?y 鏈夊叧锛屾墍浠ユ瘡琛岀畻涓€娆°€佹暣琛?
     * 鐢?32 浣嶆暣瀛楅摵锛屼唬浠蜂粠 O(鍍忕礌) 鐨勫洓鍒欒繍绠楅檷鍒?O(琛?銆?*/
    /* 鍗￠€氭。鐨勫簳鑹蹭笉璇ユ槸"鍦烘櫙鍘熻壊纭媺鏄庢殫"锛氶偅鏍烽ケ鍜屽害鍘熷皝涓嶅姩锛屼竴閬撲寒闈掑氨浠?
     * 涓婇摵鍒颁笅锛屾瘮涓讳綋鎶㈢溂銆傝繖閲屾妸搴曡壊涔熷綊杩涜壊鏉匡細鍙繚鐣欏畠灞炰簬鍝竴鏃忚壊鐩革紝
     * 楗卞拰搴﹀帇鍒?0.16锛堟瘮浠讳綍鐗╀綋閮戒綆锛夛紝鏄庡害鍥哄畾 0.28鈫?.46 鐨勪袱妗ｄ箣闂磋繃娓°€?
     * 缁撴灉鏄竴灞?瀹夐潤鐨勬按"锛岀墿浣撹嚜宸辫烦鍑烘潵銆?*/
    float bh = 200.0f, bs = 0.17f, bv0 = 0.40f, bv1 = 0.60f;
    const bool cartoon_bg = zdog_cartoon_mode();
    if(cartoon_bg)
    {
        float r = base[0], g = base[1], b = base[2];
        float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
        float h = 200.0f;
        if(mx - mn > 1e-5f)
        {
            if(mx == r)      h = 60.0f * std::fmod((g - b) / (mx - mn), 6.0f);
            else if(mx == g) h = 60.0f * ((b - r) / (mx - mn) + 2.0f);
            else             h = 60.0f * ((r - g) / (mx - mn) + 4.0f);
            if(h < 0.0f) h += 360.0f;
        }
        static const float bg_anchor[3] = {95.0f, 190.0f, 212.0f};
        int hb2 = 1; float hd2 = 1e9f;
        for(int i = 0; i < 3; ++i)
        {
            float d = std::fabs(h - bg_anchor[i]);
            if(d > 180.0f) d = 360.0f - d;
            if(d < hd2) { hd2 = d; hb2 = i; }
        }
        bh = bg_anchor[hb2];
    }
    const float topk = 0.34f, botk = 1.06f;
    for(int y = 0; y < t.height; ++y)
    {
        float f = t.height > 1 ? (float) y / (float) (t.height - 1) : 0.0f;
        unsigned char cr, cg, cb;
        if(cartoon_bg)
        {
            float v = bv0 + (bv1 - bv0) * f;
            float c = v * bs, x = c * (1.0f - std::fabs(std::fmod(bh / 60.0f, 2.0f) - 1.0f));
            float m = v - c, rr = 0, gg = 0, bb = 0;
            if(bh < 60)       { rr = c; gg = x; }
            else if(bh < 120) { rr = x; gg = c; }
            else if(bh < 180) { gg = c; bb = x; }
            else if(bh < 240) { gg = x; bb = c; }
            else if(bh < 300) { rr = x; bb = c; }
            else              { rr = c; bb = x; }
            cr = (unsigned char) std::max(0.0f, std::min(255.0f, (rr + m) * 255.0f));
            cg = (unsigned char) std::max(0.0f, std::min(255.0f, (gg + m) * 255.0f));
            cb = (unsigned char) std::max(0.0f, std::min(255.0f, (bb + m) * 255.0f));
        }
        else
        {
            float k = topk + (botk - topk) * f;
            cr = (unsigned char) std::max(0.0f, std::min(255.0f, base[0] * k * 255.0f));
            cg = (unsigned char) std::max(0.0f, std::min(255.0f, base[1] * k * 255.0f));
            cb = (unsigned char) std::max(0.0f, std::min(255.0f, base[2] * k * 255.0f));
        }
        unsigned char ca = 255; /* 涓庢棫鐨勯€愬儚绱犺矾寰勪竴鑷达細搴曡壊鎭掍笉閫忔槑 */
        /* 鐩爣鍍忕礌瀛楁寜鑷繁鐨勯€氶亾浣嶇Щ鎷艰锛屼笉涓庣紦瀛橀噷鍒殑鍋囪鑰﹀悎銆?*/
        uint32_t px = ((uint32_t) cr << t.rshift) | ((uint32_t) cg << t.gshift) |
                      ((uint32_t) cb << t.bshift) | ((uint32_t) ca << t.ashift);
        std::fill(t.pixels + (size_t) y * (size_t) t.width,
                  t.pixels + (size_t) (y + 1) * (size_t) t.width, px);
    }
}

/* 鐗囧厓鐫€鑹插櫒鍙湁涓€鍙?`gl_FragColor = vec4(1, 1, 0, 1);` 杩欑被绾父閲忔椂锛?
 * frag_plan 璁や笉鍑烘潵锛堝畠鍙鐞?uniform/varying/texture 鐨勭粍鍚堬級锛屼簬鏄?
 * 绾父閲忚壊鐨勭嚎妗嗛〉锛?d-test锛変互鍓嶆暣椤靛彧鍓?clear 鑹层€傝繖閲岃ˉ涓€鏉″父閲忚В鏋愩€?*/
static bool frag_const_rgba(const ZProgram &p, float out[4])
{
    std::string fs;
    for(GLuint id : p.shaders)
    {
        auto it = g_ctx.shaders.find(id);
        if(it != g_ctx.shaders.end() && it->second.type == GL_FRAGMENT_SHADER) fs += it->second.source;
    }
    if(fs.empty()) return false;
    size_t v0 = fs.find("gl_FragColor");
    if(v0 == std::string::npos) return false;
    size_t eq = fs.find('=', v0);
    if(eq == std::string::npos) return false;
    size_t lp = fs.find('(', eq);
    if(lp == std::string::npos) return false;
    size_t rp = fs.find(')', lp);
    if(rp == std::string::npos) return false;
    std::string args = fs.substr(lp + 1, rp - lp - 1);
    for(char &c : args)
        if(c == ',') c = ' ';
    std::istringstream in(args);
    float n[4] = {0, 0, 0, 1};
    int cnt = 0;
    std::string tok;
    while(in >> tok)
    {
        if(cnt >= 4) return false;
        char *end = nullptr;
        float val = std::strtof(tok.c_str(), &end);
        if(end == tok.c_str() || (end && *end != '\0')) return false;  /* 闈炵函鏁板瓧锛歷ec3(1,0,0).r 涔嬬被锛屼氦缁欏埆鐨勮矾寰?*/
        n[cnt++] = val;
    }
    if(cnt == 1) { n[1] = n[2] = n[0]; n[3] = 1.0f; }
    if(cnt != 1 && cnt != 3 && cnt != 4) return false;
    out[0] = n[0]; out[1] = n[1]; out[2] = n[2]; out[3] = n[3];
    return true;
}

/* 绾挎鐨勫儚绱犵骇鍏夋爡锛氭寜灞忓箷绌洪棿璧?DDA锛屾瘡姝ユ部娉曞悜鍙栨暣鍚庣洊 2 涓儚绱犮€?
 * 涔嬪墠鐢?涓や釜涓夎褰㈡嫾涓€鏉＄粏闀垮甫"鐨勫啓娉曪紝鍏变韩瀵硅绾挎濂借惤鍦ㄥ儚绱犱腑蹇冩椂锛?
 * 涓や晶鐨勮鐩栧垽鎹诞鐐硅宸浉鍙?鈥斺€?鍗婁釜鍍忕礌琚袱杈瑰悓鏃跺垽鎺夛紝闀跨嚎涓婂嚭鐜颁竴涓?
 * 铏氱嚎鐘剁殑缂濓紙2d-test 鐨勬í绾垮氨鏄繖涔堟柇鐨勶級銆侱DA 姣忎竴姝ラ兘钀藉儚绱狅紝涓嶄細鏂€?*/
static void draw_line_band(const ZProgram &p, const ZTexture *tex, float gain,
                           float ax, float ay, float bx, float by,
                           float za, float zb, const float uv0[2], const float uv1[2],
                           const float ca[3], const float cb[3], Target &t)
{
    float dx = bx - ax, dy = by - ay;
    float len = std::sqrt(dx * dx + dy * dy);
    if(len < 0.5f) return;
    /* 娉曞悜鍙栨暣鎴愭暣鍍忕礌锛氭按骞崇嚎鍙鐩栦笅闈竴琛岋紝鍨傜洿绾垮彧澶氱洊鍙宠竟涓€鍒楋紝
     * 涓嶄細鍥犱负鍗婂儚绱犳姈鍔ㄥ湪鐩搁偦 draw 涔嬮棿閿欎綅銆?*/
    int ox = (int) std::lround(-dy / len);
    int oy = (int) std::lround(dx / len);
    if(ox == 0 && oy == 0) oy = 1;
    int steps = (int) std::ceil(std::max(std::fabs(dx), std::fabs(dy)));
    if(steps < 1) steps = 1;
    const size_t depth_n = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.depth_test && g_ctx.lit_depth.size() != depth_n) { g_ctx.lit_depth.assign(depth_n, 0xffffu); g_hiz_dirty = true; }
    unsigned short *zbuf = g_ctx.depth_test && !g_ctx.lit_depth.empty() ? g_ctx.lit_depth.data() : nullptr;
    const float base_a = (p.color[3] > 0 ? p.color[3] : 1.0f);
    for(int i = 0; i <= steps; ++i)
    {
        float u = (float) i / (float) steps;
        float x = ax + dx * u, y = ay + dy * u, z = za + (zb - za) * u;
        int px = (int) std::floor(x), py = (int) std::floor(y);
        unsigned char c[4] = {255, 255, 255, 255};
        if(tex)
        {
            float uu = uv0[0] + (uv1[0] - uv0[0]) * u;
            float vv = uv0[1] + (uv1[1] - uv0[1]) * u;
            sample_texture(*tex, uu, vv, c);
        }
        float tr = ca[0] + (cb[0] - ca[0]) * u;
        float tg = ca[1] + (cb[1] - ca[1]) * u;
        float tb = ca[2] + (cb[2] - ca[2]) * u;
        float r = (float) c[0] * tr * gain;
        float gg = (float) c[1] * tg * gain;
        float bb = (float) c[2] * tb * gain;
        float a = (float) c[3] * base_a;
        unsigned short depth = (unsigned short) std::max(0.0f, std::min(65535.0f,
            (z * 0.5f + 0.5f) * 65535.0f));
        for(int k = 0; k < 2; ++k)
        {
            int sx = px + k * ox, sy = py + k * oy;
            if(sx < 0 || sy < 0 || sx >= t.width || sy >= t.height) continue;
            size_t di = (size_t) sy * (size_t) t.width + (size_t) sx;
            if(zbuf)
            {
                unsigned short old = zbuf[di];
                bool pass = false;
                switch(g_ctx.depth_func)
                {
                case GL_NEVER: pass = false; break;
                case GL_LESS: pass = depth <= old + 1; break;
                case GL_EQUAL: pass = (depth > old ? depth - old : old - depth) <= 1; break;
                case GL_LEQUAL: pass = depth <= old + 1; break;
                case GL_GREATER: pass = depth > old; break;
                case GL_NOTEQUAL: pass = depth != old; break;
                case GL_GEQUAL: pass = depth >= old; break;
                default: pass = true; break;
                }
                if(!pass) continue;
                if(g_ctx.depth_mask) zbuf[di] = depth;
            }
            store_pixel(t, di, r, gg, bb, a);
        }
    }
}

/* ===================================================================
 * Generic GLSL draw path (interpreter based).
 * Opt-in through ZCAT_GENERIC=1; specialized per-shader paths stay until
 * this one has been proven on every sample page.
 * =================================================================== */

static bool generic_on()
{
    static const bool v = [](){ const char *e = std::getenv("ZCAT_GENERIC"); return !(e && e[0] && (std::strcmp(e, "0") == 0 || std::strcmp(e, "false") == 0)); }();
    return v;
}
static bool generic_dbg()
{
    static const bool v = [](){ const char *e = std::getenv("ZCAT_GENERIC_DEBUG"); return e && e[0] && std::strcmp(e, "0") != 0 && std::strcmp(e, "false") != 0; }();
    return v;
}

static int gl_type_floats(GLenum ty)
{
    switch(ty)
    {
        case GL_FLOAT: case GL_INT: case GL_BOOL: return 1;
        case GL_SAMPLER_2D: case GL_SAMPLER_CUBE: return 1;
        case GL_FLOAT_VEC2: return 2;
        case GL_FLOAT_VEC3: return 3;
        case GL_FLOAT_VEC4: return 4;
        case GL_FLOAT_MAT2: return 4;
        case GL_FLOAT_MAT3: return 9;
        case GL_FLOAT_MAT4: return 16;
    }
    return 0;
}

static std::string gl_type_name(GLenum ty)
{
    switch(ty)
    {
        case GL_FLOAT: return "float";
        case GL_INT: return "int";
        case GL_BOOL: return "bool";
        case GL_SAMPLER_2D: return "sampler2D";
        case GL_SAMPLER_CUBE: return "samplerCube";
        case GL_FLOAT_VEC2: return "vec2";
        case GL_FLOAT_VEC3: return "vec3";
        case GL_FLOAT_VEC4: return "vec4";
        case GL_FLOAT_MAT2: return "mat2";
        case GL_FLOAT_MAT3: return "mat3";
        case GL_FLOAT_MAT4: return "mat4";
    }
    return "";
}

static const ZTexture *generic_tex2d(int unit)
{
    if(unit < 0 || unit >= 8) return nullptr;
    auto it = g_ctx.textures.find(g_ctx.bound_texture[unit]);
    return it == g_ctx.textures.end() ? nullptr : &it->second;
}
static const ZTexture *generic_texcube(int unit)
{
    if(unit < 0 || unit >= 8) return nullptr;
    auto it = g_ctx.textures.find(g_ctx.bound_cube[unit]);
    return it == g_ctx.textures.end() ? nullptr : &it->second;
}

static int g_samp_px = -1, g_samp_py = -1;   /* ????????,? LOD ?? */
struct SampPrev { float u = 0.0f; float v = 0.0f; int px = -1; int py = -1; };
static SampPrev g_samp_prev[8];
static bool g_mip_on = (std::getenv("ZCAT_NO_MIP") == nullptr);

static void generic_sample2d(void *, int unit, float u, float v, float out[4])
{
    unsigned char c[4] = {0, 0, 0, 255};
    const ZTexture *tx = generic_tex2d(unit);
    float lod = 0.0f;
    if(tx && g_mip_on && !tx->mips.empty() && tx->min_filter != GL_NEAREST &&
       tx->min_filter != GL_LINEAR && unit >= 0 && unit < 8)
    {
        /* ????????? UV ?? dUV/dx,? mip ???,???? quad ??? */
        SampPrev &sp = g_samp_prev[unit];
        if(sp.px == g_samp_px - 1 && sp.py == g_samp_py)
        {
            const float du = std::fabs(u - sp.u) * (float) tx->width;
            const float dv = std::fabs(v - sp.v) * (float) tx->height;
            const float m = std::max(du, dv);
            if(m > 1e-6f) lod = std::log2(m);
        }
        sp.u = u; sp.v = v; sp.px = g_samp_px; sp.py = g_samp_py;
    }
    if(tx) sample_texture_lod(*tx, u, v, lod, c);
    else
    {
        float f = (((int) (u * 8.0f) + (int) (v * 8.0f)) & 1) ? 255.0f : 0.0f;
        c[0] = c[1] = c[2] = (unsigned char) f;
        c[3] = 255;
    }
    for(int i = 0; i < 4; ++i) out[i] = (float) c[i] * (1.0f / 255.0f);
}

static void generic_samplecube(void *, int unit, const float dir[3], float out[4])
{
    unsigned char c[4] = {0, 0, 0, 255};
    const ZTexture *tx = generic_texcube(unit);
    if(tx && !sample_cube(*tx, dir, c))
        c[0] = c[1] = c[2] = 0;
    for(int i = 0; i < 4; ++i) out[i] = (float) c[i] * (1.0f / 255.0f);
}

/* ---------------- generic path: lines and points ----------------
 * Until now only the triangle families were routed into the interpreter; LINES /
 * LINE_STRIP / LINE_LOOP / POINTS fell back to the legacy draw_line_band path.
 * This routine runs the interpreted VS per vertex, walks the segment in screen
 * space (DDA with one fragment per touched pixel), then runs the interpreted FS
 * for each fragment, using the same depth/blend/store logic as the triangle path.
 * Line width is fixed at 1 px and gl_PointSize is treated as 1: both are
 * unreliable on the RV1106 target anyway. */
/* Scissor rect (GL origin at bottom-left) -> top-down row range used by this engine. */
static void scissor_clamp_px(int width, int height, int *minx, int *maxx, int *miny, int *maxy)
{
    if(!g_ctx.scissor_test) return;
    const int sx = g_ctx.scissor_box[0], sy = g_ctx.scissor_box[1];
    const int sw = g_ctx.scissor_box[2], sh = g_ctx.scissor_box[3];
    const int rx0 = std::max(0, sx), rx1 = std::min(width - 1, sx + sw - 1);
    const int ry0 = std::max(0, height - (sy + sh)), ry1 = std::min(height - 1, height - sy - 1);
    if(rx0 > *maxx || rx1 < *minx || ry0 > *maxy || ry1 < *miny) { *minx = 1; *maxx = 0; return; }
    *minx = std::max(*minx, rx0); *maxx = std::min(*maxx, rx1);
    *miny = std::max(*miny, ry0); *maxy = std::min(*maxy, ry1);
}

static void draw_generic_prims(const ZProgram &p, const std::vector<GLuint> &indices,
                               Target &t, bool points)
{
    const auto rs_t0 = std::chrono::steady_clock::now();
    struct RsTimer { std::chrono::steady_clock::time_point t0;
                     ~RsTimer() { g_rs_draw_ms += std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - t0).count(); } } rs_tm{rs_t0};
    ProfAcc pa(g_prof_lit_ms);
    mini_ele::GlslProgram *g = p.glsl;
    if(!g) return;
    int nvary = mini_ele::glsl_varying_floats(g);
    if(nvary < 0) nvary = 0;
    int nmax = 1;
    for(const ZActiveAttrib &a : p.attribs)
        if(a.location >= 0 && a.location + 1 > nmax) nmax = a.location + 1;
    static std::vector<float> s_abuf;
    static std::vector<float> s_ubuf;
    static std::vector<float> s_vthree;
    if((int) s_abuf.size() < nmax * 4) s_abuf.resize((size_t) nmax * 4);
    if((int) s_ubuf.size() < p.glsl_uni_floats + 4) s_ubuf.resize((size_t) p.glsl_uni_floats + 4);
    if((int) s_vthree.size() < 4 * nvary + 8) s_vthree.resize((size_t) 4 * nvary + 8);
    /* Post-transform vertex cache: consecutive triangles share vertices, and the
       attribute + uniform state is fixed for the whole draw call. */
    enum { VC_N = 64 };
    static size_t s_vc_key[VC_N];
    static unsigned char s_vc_ok[VC_N];
    static float s_vc_clip[VC_N][4];
    static std::vector<float> s_vc_vary;
    static int s_vc_nvary = -1;
    if(s_vc_nvary != nvary)
    {
        s_vc_nvary = nvary;
        s_vc_vary.assign((size_t) VC_N * (size_t) std::max(nvary, 1), 0.0f);
    }
    for(int i = 0; i < VC_N; ++i) s_vc_key[i] = (size_t) -1;
    std::fill(s_ubuf.begin(), s_ubuf.end(), 0.0f);
    std::fill(s_abuf.begin(), s_abuf.end(), 0.0f);
    for(size_t i = 0; i < p.uniforms.size() && i < p.glsl_uni_off.size(); ++i)
    {
        const ZUniform &u = p.uniforms[i];
        int off = p.glsl_uni_off[i];
        if(off < 0) continue;
        int n = gl_type_floats(u.type);
        if(n <= 0) continue;
        if(u.type == GL_FLOAT_MAT2 || u.type == GL_FLOAT_MAT3 || u.type == GL_FLOAT_MAT4)
        {
            for(int k = 0; k < n; ++k) s_ubuf[off + k] = u.m[k];
        }
        else if(u.type == GL_INT || u.type == GL_BOOL ||
                u.type == GL_SAMPLER_2D || u.type == GL_SAMPLER_CUBE)
        {
            s_ubuf[off] = (float) u.i[0];
        }
        else
        {
            for(int k = 0; k < n; ++k) s_ubuf[off + k] = u.f[k];
        }
    }

    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    const size_t npx = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.lit_depth.size() != npx) g_ctx.lit_depth.assign(npx, 0xffffu);
    const bool dt_on = g_ctx.depth_test;
    const bool dmask_on = g_ctx.depth_mask;
    const int df_id = (int) g_ctx.depth_func;
    const bool late_z = mini_ele::glsl_uses_fragdepth(g) != 0;
    /* viewport band in top-down screen rows */
    const int vy_top = t.height - (vy + vh);
    const int vy_bot = t.height - vy - 1;
    int failures = 0;
    g_samp_px = -1; g_samp_py = -1;
    for(int si = 0; si < 8; ++si) g_samp_prev[si].px = -1;
    long frags = 0;
    long fsbatch = 0;
    double fs_us = 0.0;
    std::chrono::steady_clock::time_point bstart;
    auto gt0 = std::chrono::steady_clock::now();

    const int nvert = points ? 1 : 2;
    for(size_t k = 0; k + (size_t) nvert - 1 < indices.size(); k += (size_t) nvert)
    {
        float x[2] = {0, 0}, y[2] = {0, 0}, z[2] = {0, 0}, invw[2] = {0, 0};
        bool vfail = false;
        for(int v = 0; v < nvert; ++v)
        {
            int vi = (int) indices[k + v];
            for(const ZActiveAttrib &a : p.attribs)
            {
                if(a.location < 0 || a.location + 1 > nmax) continue;
                float tmp[4] = {0, 0, 0, 1};
                read_attrib(a.location, vi, tmp);
                for(int j = 0; j < 4; ++j) s_abuf[a.location * 4 + j] = tmp[j];
            }
            float pos[4] = {0, 0, 0, 1};
            if(!mini_ele::glsl_run_vertex(g, s_abuf.data(), s_ubuf.data(),
                                          &s_vthree[(size_t) v * nvary], pos))
            {
                if(generic_dbg() && failures < 4)
                {
                    ++failures;
                    std::fprintf(stderr, "[zcat-generic] VS failed (line): %s\n",
                                 mini_ele::glsl_last_error(g));
                }
                vfail = true;
                break;
            }
            if(pos[3] < 1e-5f) { vfail = true; break; }
            float nx, ny;
            zdog_ndc(pos, nx, ny);
            x[v] = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
            y[v] = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
            z[v] = pos[2] / pos[3];
            invw[v] = 1.0f / pos[3];
        }
        if(vfail) continue;

        int psize = 1;
        if(points)
        {
            float ps = 1.0f;
            if(mini_ele::glsl_last_point_size(g, &ps))
                psize = (int) std::lround(ps);
            if(psize < 1) psize = 1;
            if(psize > 64) psize = 64;
        }
        int steps = 1;
        if(!points)
        {
            float dxs = x[1] - x[0], dys = y[1] - y[0];
            steps = (int) std::ceil(std::max(std::fabs(dxs), std::fabs(dys)));
            if(steps < 1) steps = 1;
            if(steps > 4096) steps = 4096;
        }
        else steps = psize * psize - 1;
        for(int i = 0; i <= steps; ++i)
        {
            const float tt = points ? 0.0f : (float) i / (float) steps;
            const float fx = points ? (x[0] + (float) ((i % psize) - psize / 2))
                                    : x[0] + (x[1] - x[0]) * tt;
            const float fy = points ? (y[0] + (float) ((i / psize) - psize / 2))
                                    : y[0] + (y[1] - y[0]) * tt;
            if(points)
                mini_ele::glsl_set_point_coord(g,
                    psize > 1 ? ((float) (i % psize) + 0.5f) / (float) psize : 0.5f,
                    psize > 1 ? 1.0f - ((float) (i / psize) + 0.5f) / (float) psize : 0.5f);
            int px = (int) std::floor(fx), py = (int) std::floor(fy);
            if(px < 0 || px >= t.width || py < 0 || py >= t.height) continue;
            if(px < vx || px >= vx + vw || py < vy_top || py > vy_bot) continue;
            if(g_ctx.scissor_test)
            {
                const int scx = g_ctx.scissor_box[0], scy = g_ctx.scissor_box[1];
                if(px < scx || px >= scx + g_ctx.scissor_box[2]) continue;
                if(py < t.height - (scy + g_ctx.scissor_box[3]) || py >= t.height - scy) continue;
            }
            float pw0 = (1.0f - tt) * invw[0];
            float pw1 = points ? 0.0f : tt * invw[1];
            float sum = pw0 + pw1;
            if(std::fabs(sum) < 1e-9f) continue;
            const float inv_sum = 1.0f / sum;
            pw0 *= inv_sum;
            pw1 *= inv_sum;
            const float zn = points ? z[0] : z[0] * pw0 + z[1] * pw1;
            unsigned short depth = (unsigned short)
                (zn <= 0.0f ? 0u : (zn >= 1.0f ? 65535u : zn * 65535.0f));
            const size_t di = (size_t) py * (size_t) t.width + (size_t) px;
            if(dt_on && !late_z)
            {
                const unsigned short old = g_ctx.lit_depth[di];
                bool pass;
                if(df_id == GL_LESS || df_id == GL_LEQUAL) pass = depth <= old + 1;
                else if(df_id == GL_NEVER) pass = false;
                else if(df_id == GL_GREATER) pass = depth > old;
                else if(df_id == GL_GEQUAL) pass = depth >= old;
                else if(df_id == GL_NOTEQUAL) pass = depth != old;
                else if(df_id == GL_EQUAL) pass = (depth > old ? depth - old : old - depth) <= 1;
                else pass = true;
                if(!pass) continue;
                if(dmask_on) g_ctx.lit_depth[di] = depth;
            }
            if(points)
            {
                for(int c = 0; c < nvary; ++c)
                    s_vthree[(size_t) 3 * nvary + c] = s_vthree[(size_t) 0 * nvary + c];
            }
            else
            {
                for(int c = 0; c < nvary; ++c)
                    s_vthree[(size_t) 3 * nvary + c] =
                        s_vthree[(size_t) 0 * nvary + c] * pw0 +
                        s_vthree[(size_t) 1 * nvary + c] * pw1;
            }
            float fc[4] = {(float) px + 0.5f, (float) t.height - (float) py - 0.5f,
                           zn, inv_sum};
            float col[4] = {0, 0, 0, 1};
            int disc = 0;
            if((fsbatch & 63) == 0) bstart = std::chrono::steady_clock::now();
            g_samp_px = px; g_samp_py = py;
            int fsok = mini_ele::glsl_run_fragment_cube(g, &s_vthree[(size_t) 3 * nvary],
                                                        s_ubuf.data(), fc, 1,
                                                        generic_sample2d, nullptr,
                                                        generic_samplecube, nullptr,
                                                        &disc, col);
            if((fsbatch & 63) == 63)
                fs_us += std::chrono::duration<double, std::micro>(
                             std::chrono::steady_clock::now() - bstart).count();
            ++fsbatch;
            if(!fsok)
            {
                if(generic_dbg() && failures < 4)
                {
                    ++failures;
                    std::fprintf(stderr, "[zcat-generic] FS failed (line): %s\n",
                                 mini_ele::glsl_last_error(g));
                }
                continue;
            }
            if(disc) continue;
            if(late_z)
            {
                float fd = zn;
                if(mini_ele::glsl_last_frag_depth(g, &fd))
                {
                    fd = std::max(0.0f, std::min(1.0f, fd));
                    depth = (unsigned short) (fd * 65535.0f);
                    if(dt_on)
                    {
                        const unsigned short old = g_ctx.lit_depth[di];
                        bool pass;
                        if(df_id == GL_LESS || df_id == GL_LEQUAL) pass = depth <= old + 1;
                        else if(df_id == GL_NEVER) pass = false;
                        else if(df_id == GL_GREATER) pass = depth > old;
                        else if(df_id == GL_GEQUAL) pass = depth >= old;
                        else if(df_id == GL_NOTEQUAL) pass = depth != old;
                        else if(df_id == GL_EQUAL) pass = (depth > old ? depth - old : old - depth) <= 1;
                        else pass = true;
                        if(!pass) continue;
                    }
                    if(dmask_on) g_ctx.lit_depth[di] = depth;
                }
            }
            float rr = std::max(0.0f, std::min(1.0f, col[0]));
            float gg = std::max(0.0f, std::min(1.0f, col[1]));
            float bb = std::max(0.0f, std::min(1.0f, col[2]));
            float aa = std::max(0.0f, std::min(1.0f, col[3]));
            ++frags;
            store_pixel(t, di, rr * 255.0f, gg * 255.0f, bb * 255.0f, aa * 255.0f);
        }
    }

    if(generic_dbg())
    {
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - gt0).count();
        std::fprintf(stderr, "[zcat-generic] draw done %s n=%zu frags=%ld failures=%d ms=%.1f"
                             " fs_us=%.0f per_frag=%.0fns\n",
                     points ? "points" : "lines", indices.size(), frags, failures, ms, fs_us,
                     frags ? fs_us * 1000.0 / (double) frags : 0.0);
    }
}

static void draw_generic(const ZProgram &p, const std::vector<GLuint> &indices, Target &t)
{
    const auto rs_t0 = std::chrono::steady_clock::now();
    struct RsTimer { std::chrono::steady_clock::time_point t0;
                     ~RsTimer() { g_rs_draw_ms += std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - t0).count(); } } rs_tm{rs_t0};
    ProfAcc pa(g_prof_lit_ms);
    mini_ele::GlslProgram *g = p.glsl;
    if(!g) return;
    int nvary = mini_ele::glsl_varying_floats(g);
    if(nvary < 0) nvary = 0;
    int nmax = 1;
    for(const ZActiveAttrib &a : p.attribs)
        if(a.location >= 0 && a.location + 1 > nmax) nmax = a.location + 1;
    static std::vector<float> s_abuf;
    static std::vector<float> s_ubuf;
    static std::vector<float> s_vthree;
    if((int) s_abuf.size() < nmax * 4) s_abuf.resize((size_t) nmax * 4);
    if((int) s_ubuf.size() < p.glsl_uni_floats + 4) s_ubuf.resize((size_t) p.glsl_uni_floats + 4);
    if((int) s_vthree.size() < 4 * nvary + 8) s_vthree.resize((size_t) 4 * nvary + 8);
    /* Post-transform vertex cache: consecutive triangles share vertices, and the
       attribute + uniform state is fixed for the whole draw call. */
    enum { VC_N = 64 };
    static size_t s_vc_key[VC_N];
    static unsigned char s_vc_ok[VC_N];
    static float s_vc_clip[VC_N][4];
    static std::vector<float> s_vc_vary;
    static int s_vc_nvary = -1;
    if(s_vc_nvary != nvary)
    {
        s_vc_nvary = nvary;
        s_vc_vary.assign((size_t) VC_N * (size_t) std::max(nvary, 1), 0.0f);
    }
    for(int i = 0; i < VC_N; ++i) s_vc_key[i] = (size_t) -1;
    std::fill(s_ubuf.begin(), s_ubuf.end(), 0.0f);
    std::fill(s_abuf.begin(), s_abuf.end(), 0.0f);

    for(size_t i = 0; i < p.uniforms.size() && i < p.glsl_uni_off.size(); ++i)
    {
        const ZUniform &u = p.uniforms[i];
        int off = p.glsl_uni_off[i];
        if(off < 0) continue;
        int n = gl_type_floats(u.type);
        if(n <= 0) continue;
        const int usize = u.size > 1 ? u.size : 1;
        const int ulim = (int) s_ubuf.size() - off;
        if(u.type == GL_FLOAT_MAT2 || u.type == GL_FLOAT_MAT3 || u.type == GL_FLOAT_MAT4)
        {
            for(int k = 0; k < n && k < ulim; ++k) s_ubuf[off + k] = u.m[k];
        }
        else if(usize > 1)
        {
            int q = (int) u.elems.size();
            if(q > n * usize) q = n * usize;
            for(int k = 0; k < q && k < ulim; ++k) s_ubuf[off + k] = u.elems[(size_t) k];
        }
        else if(u.type == GL_INT || u.type == GL_BOOL ||
                u.type == GL_SAMPLER_2D || u.type == GL_SAMPLER_CUBE)
        {
            if(ulim > 0) s_ubuf[off] = (float) u.i[0];
        }
        else
        {
            for(int k = 0; k < n && k < ulim; ++k) s_ubuf[off + k] = u.f[k];
        }
    }

    int vx = t.viewport[0], vy = t.viewport[1];
    int vw = t.viewport[2], vh = t.viewport[3];
    if(vw <= 0) { vw = t.width; vx = 0; }
    if(vh <= 0) { vh = t.height; vy = 0; }
    const size_t npx = (size_t) std::max(0, t.width) * (size_t) std::max(0, t.height);
    if(g_ctx.lit_depth.size() != npx) g_ctx.lit_depth.assign(npx, 0xffffu);
    const bool dt_on = g_ctx.depth_test;
    const bool dmask_on = g_ctx.depth_mask;
    const int df_id = (int) g_ctx.depth_func;
    const bool late_z = mini_ele::glsl_uses_fragdepth(g) != 0;
    int failures = 0;
    g_samp_px = -1; g_samp_py = -1;
    for(int si = 0; si < 8; ++si) g_samp_prev[si].px = -1;
    long frags = 0;
    long fsbatch = 0;
    double fs_us = 0.0;
    std::chrono::steady_clock::time_point bstart;
    auto gt0 = std::chrono::steady_clock::now();

    for(size_t k = 0; k + 2 < indices.size(); k += 3)
    {
        float clip[3][4];
        for(int v = 0; v < 3; ++v)
        {
            int vi = (int) indices[k + v];
            const int vc = vi & (VC_N - 1);
            float *dst_vary = &s_vthree[(size_t) v * (size_t) nvary];
            if(s_vc_key[vc] == (size_t) vi)
            {
                if(!s_vc_ok[vc]) continue;
                for(int j = 0; j < 4; ++j) clip[v][j] = s_vc_clip[vc][j];
                const float *src_vary = &s_vc_vary[(size_t) vc * (size_t) std::max(nvary, 1)];
                for(int c = 0; c < nvary; ++c) dst_vary[c] = src_vary[c];
                continue;
            }
            for(const ZActiveAttrib &a : p.attribs)
            {
                if(a.location < 0 || a.location + 1 > nmax) continue;
                float tmp[4] = {0, 0, 0, 1};
                read_attrib(a.location, vi, tmp);
                for(int j = 0; j < 4; ++j) s_abuf[a.location * 4 + j] = tmp[j];
            }
            float pos[4] = {0, 0, 0, 1};
            const auto vs_t0 = std::chrono::steady_clock::now();
            const bool vsok = mini_ele::glsl_run_vertex(g, s_abuf.data(), s_ubuf.data(),
                                                        dst_vary, pos) != 0;
            g_prof_vs_ms += std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - vs_t0).count();
            s_vc_key[vc] = (size_t) vi;
            s_vc_ok[vc] = vsok ? 1 : 0;
            if(!vsok)
            {
                if(generic_dbg() && failures < 4)
                {
                    ++failures;
                    std::fprintf(stderr, "[zcat-generic] VS failed: %s\n",
                                 mini_ele::glsl_last_error(g));
                }
                continue;
            }
            for(int j = 0; j < 4; ++j) s_vc_clip[vc][j] = pos[j];
            float *store_vary = &s_vc_vary[(size_t) vc * (size_t) std::max(nvary, 1)];
            for(int c = 0; c < nvary; ++c) store_vary[c] = dst_vary[c];
            for(int j = 0; j < 4; ++j) clip[v][j] = pos[j];
        }
        if(failures) continue;
        if(clip[0][3] < 1e-5f || clip[1][3] < 1e-5f || clip[2][3] < 1e-5f) continue;

        float x[3], y[3], z[3], invw[3];
        for(int i = 0; i < 3; ++i)
        {
            float nx, ny;
            zdog_ndc(clip[i], nx, ny);
            x[i] = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
            y[i] = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
            z[i] = clip[i][2] / clip[i][3];
            invw[i] = 1.0f / clip[i][3];
        }
        int x0 = (int) std::floor(std::min(x[0], std::min(x[1], x[2])));
        int x1 = (int) std::ceil(std::max(x[0], std::max(x[1], x[2])));
        int y0 = (int) std::floor(std::min(y[0], std::min(y[1], y[2])));
        int y1 = (int) std::ceil(std::max(y[0], std::max(y[1], y[2])));
        int minx = std::max(0, x0), maxx = std::min(t.width - 1, x1);
                int miny = std::max(0, y0), maxy = std::min(t.height - 1, y1);
        scissor_clamp_px(t.width, t.height, &minx, &maxx, &miny, &maxy);
        if(minx > maxx || miny > maxy) continue;
        float d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
        if(std::fabs(d) < 1e-6f) continue;
        const float inv_d = 1.0f / d;
        const float e0y = y[1] - y[2], e0x = x[2] - x[1];
        const float e1y = y[2] - y[0], e1x = x[0] - x[2];
        const float s0_base = -e0y * x[2] - e0x * y[2];
        const float s1_base = -e1y * x[2] - e1x * y[2];

        const int rs = rscale_step(t);
        const bool coarse = rs > 1 && rscale_target(t);
        if(coarse) rscale_note_coarse(t, rs);
        for(int py = miny; py <= maxy; ++py)
        {
            if(coarse && (py % rs)) continue;
            const float fy = (float) py + 0.5f;
            unsigned short *drow = &g_ctx.lit_depth[0] + (size_t) py * (size_t) t.width;
            const float s0_row = s0_base + e0x * fy;
            const float s1_row = s1_base + e1x * fy;
            const int px0 = coarse ? ((minx + rs - 1) / rs) * rs : minx;
            const int pxstep = coarse ? rs : 1;
            for(int px = px0; px <= maxx; px += pxstep)
            {
                const float fx = (float) px + 0.5f;
                float w0 = (s0_row + e0y * fx) * inv_d;
                float w1 = (s1_row + e1y * fx) * inv_d;
                float w2 = 1.0f - w0 - w1;
                if(w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                const float zn = (z[0] * w0 + z[1] * w1 + z[2] * w2) * 0.5f + 0.5f;
                unsigned short depth = (unsigned short)
                    (zn <= 0.0f ? 0u : (zn >= 1.0f ? 65535u : zn * 65535.0f));
                const size_t di = (size_t) py * (size_t) t.width + (size_t) px;
                if(dt_on && !late_z)
                {
                    const unsigned short old = drow[px];
                    bool pass;
                    if(df_id == GL_LESS || df_id == GL_LEQUAL) pass = depth <= old + 1;
                    else if(df_id == GL_NEVER) pass = false;
                    else if(df_id == GL_GREATER) pass = depth > old;
                    else if(df_id == GL_GEQUAL) pass = depth >= old;
                    else if(df_id == GL_NOTEQUAL) pass = depth != old;
                    else if(df_id == GL_EQUAL) pass = (depth > old ? depth - old : old - depth) <= 1;
                    else pass = true;
                    if(!pass) continue;
                    if(dmask_on) drow[px] = depth;
                }
                float pw0 = w0 * invw[0], pw1 = w1 * invw[1], pw2 = w2 * invw[2];
                float sum = pw0 + pw1 + pw2;
                if(std::fabs(sum) < 1e-9f) continue;
                const float inv_sum = 1.0f / sum;
                pw0 *= inv_sum; pw1 *= inv_sum; pw2 *= inv_sum;
                for(int c = 0; c < nvary; ++c)
                    s_vthree[(size_t) 3 * nvary + c] =
                        s_vthree[(size_t) 0 * nvary + c] * pw0 +
                        s_vthree[(size_t) 1 * nvary + c] * pw1 +
                        s_vthree[(size_t) 2 * nvary + c] * pw2;
                float fc[4] = {(float) px + 0.5f, (float) t.height - (float) py - 0.5f,
                               zn, inv_sum};
                float col[4] = {0, 0, 0, 1};
                int disc = 0;
                if((fsbatch & 63) == 0) bstart = std::chrono::steady_clock::now();
                g_samp_px = px; g_samp_py = py;
            int fsok = mini_ele::glsl_run_fragment_cube(g, &s_vthree[(size_t) 3 * nvary],
                                                            s_ubuf.data(), fc, 1,
                                                            generic_sample2d, nullptr,
                                                            generic_samplecube, nullptr,
                                                            &disc, col);
                if((fsbatch & 63) == 63)
                    fs_us += std::chrono::duration<double, std::micro>(
                                 std::chrono::steady_clock::now() - bstart).count();
                ++fsbatch;
                if(!fsok)
                {
                    if(generic_dbg() && failures < 4)
                    {
                        ++failures;
                        std::fprintf(stderr, "[zcat-generic] FS failed: %s\n",
                                     mini_ele::glsl_last_error(g));
                    }
                    continue;
                }
                if(disc) continue;
                if(late_z)
                {
                    float fd = zn;
                    if(mini_ele::glsl_last_frag_depth(g, &fd))
                    {
                        fd = std::max(0.0f, std::min(1.0f, fd));
                        depth = (unsigned short) (fd * 65535.0f);
                        if(dt_on)
                        {
                            const unsigned short old = drow[px];
                            bool pass;
                            if(df_id == GL_LESS || df_id == GL_LEQUAL) pass = depth <= old + 1;
                            else if(df_id == GL_NEVER) pass = false;
                            else if(df_id == GL_GREATER) pass = depth > old;
                            else if(df_id == GL_GEQUAL) pass = depth >= old;
                            else if(df_id == GL_NOTEQUAL) pass = depth != old;
                            else if(df_id == GL_EQUAL) pass = (depth > old ? depth - old : old - depth) <= 1;
                            else pass = true;
                            if(!pass) continue;
                        }
                        if(dmask_on) drow[px] = depth;
                    }
                }
                float rr = std::max(0.0f, std::min(1.0f, col[0]));
                float gg = std::max(0.0f, std::min(1.0f, col[1]));
                float bb = std::max(0.0f, std::min(1.0f, col[2]));
                float aa = std::max(0.0f, std::min(1.0f, col[3]));
                ++frags;
                store_pixel(t, di, rr * 255.0f, gg * 255.0f, bb * 255.0f, aa * 255.0f);
            }
        }
    }

    if(generic_dbg())
    {
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - gt0).count();
        std::fprintf(stderr, "[zcat-generic] draw done tris=%zu frags=%ld failures=%d ms=%.1f"
                             " fs_us=%.0f per_frag=%.0fns\n",
                     indices.size() / 3, frags, failures, ms, fs_us,
                     frags ? fs_us * 1000.0 / (double) frags : 0.0);
    }
}

static void draw_primitive(GLenum mode, const std::vector<GLuint> &indices, bool indexed)
{
    ProfAcc pa_draw(g_prof_draw_ms);
    auto dbg_t0 = std::chrono::steady_clock::now();
    s_tex_pass_pixels = 0;
    ++g_prof_draws;
    g_prof_tris += (long long) (indices.size() / 3);
    ensure_init();
    ZProgram *p = program();
    if(!p || !p->linked) return;
    Target t = target();
    if(!t.pixels) return;
    if(generic_on() && p->glsl)
{
    if(mode == GL_TRIANGLES)
    {
        draw_generic(*p, indices, t);
        return;
    }
    if(mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN)
    {
        std::vector<GLuint> tri;
        if(indices.size() >= 3) tri.reserve(indices.size() * 3);
        if(mode == GL_TRIANGLE_STRIP)
        {
            for(size_t i = 0; i + 2 < indices.size(); ++i)
            {
                if(i & 1)
                {
                    tri.push_back(indices[i + 1]);
                    tri.push_back(indices[i]);
                }
                else
                {
                    tri.push_back(indices[i]);
                    tri.push_back(indices[i + 1]);
                }
                tri.push_back(indices[i + 2]);
            }
        }
        else
        {
            for(size_t i = 1; i + 1 < indices.size(); ++i)
            {
                tri.push_back(indices[0]);
                tri.push_back(indices[i]);
                tri.push_back(indices[i + 1]);
            }
        }
        draw_generic(*p, tri, t);
        return;
    }
    if(mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP)
    {
        if(mode == GL_LINES)
        {
            draw_generic_prims(*p, indices, t, false);
            return;
        }
        std::vector<GLuint> seg;
        if(indices.size() >= 2) seg.reserve(indices.size() * 2);
        for(size_t i = 0; i + 1 < indices.size(); ++i)
        {
            seg.push_back(indices[i]);
            seg.push_back(indices[i + 1]);
        }
        if(mode == GL_LINE_LOOP && indices.size() >= 2)
        {
            seg.push_back(indices[indices.size() - 1]);
            seg.push_back(indices[0]);
        }
        draw_generic_prims(*p, seg, t, false);
        return;
    }
    if(mode == GL_POINTS)
    {
        draw_generic_prims(*p, indices, t, true);
        return;
    }
}
    if(std::getenv("ZCAT_DEDICATED_STATS"))
    {
        static int s_dedn = 0;
        if(s_dedn < 400)
        {
            ++s_dedn;
            std::fprintf(stderr, "[zcat-dedicated] prog=%u glsl=%d mode=0x%x n=%zu reason=%s\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0,
                         (unsigned) mode, indices.size(), p->glsl ? "unrouted" : "no-glsl");
        }
    }
    if(generic_on() && generic_dbg())
    {
        static int s_skipdbg = 0;
        if(s_skipdbg < 24)
        {
            ++s_skipdbg;
            std::fprintf(stderr, "[zcat-skip] prog=%u glsl=%d mode=0x%x n=%zu\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0, (unsigned) mode, indices.size());
        }
    }
    if(std::getenv("ZCAT_DEBUG_DRAW"))
        std::fprintf(stderr, "[zcat-target] fb=%u %dx%d viewport=%d,%d,%d,%d\n",
                     g_ctx.bound_framebuffer, t.width, t.height,
                     t.viewport[0], t.viewport[1], t.viewport[2], t.viewport[3]);

    /* 闈欐€佸眰鍒ゅ畾锛氭寚绾癸紙program + 绱㈠紩 + 鍏ㄩ儴 uniform锛夎繛缁?N 甯т竴鑷村氨璺宠繃銆?
     * 閲嶅缓甯у弽杩囨潵锛氬彧鏀鹃潤鎬佺殑锛屽姩鎬佺殑涓㈠純锛屼互鎷垮埌涓€寮犲共鍑€鐨勯潤鎬佸簳鍥俱€?*/
    if(static_mode() && !g_ctx.bound_framebuffer)
    {
        static int dbg_n = 0;
        if(std::getenv("ZCAT_DEBUG_STATIC") && dbg_n < 4)
        {
            ++dbg_n;
            std::fprintf(stderr, "[static-draw] t=%dx%d g=%d,%d idx=%d pass=%d\n",
                         (int) t.width, (int) t.height, g_static_w, g_static_h,
                         g_draw_idx, (int) g_static_pass);
        }
        /* 灏哄鍙樹簡灏遍噸寤洪潤鎬佸眰銆傞〉闈㈠姞杞芥湡鐢诲埌绂诲睆澶х紦鍐诧紙1024锛夛紝璺戣捣鏉ュ悗
         * 鎵嶈惤鍒?canvas 鑷繁鐨勫昂瀵革紙400x300锛夛紝涓や釜闃舵灏哄涓嶅悓銆?*/
        if(t.width > 0 && t.height > 0 &&
           ((int) t.width != g_static_w || (int) t.height != g_static_h))
        {
            static int ini_n = 0;
            if(std::getenv("ZCAT_DEBUG_STATIC") && ini_n < 6)
            {
                ++ini_n;
                std::fprintf(stderr, "[static-init] %dx%d -> %dx%d\n",
                             g_static_w, g_static_h, (int) t.width, (int) t.height);
            }
            g_static_w = t.width;
            g_static_h = t.height;
            size_t cn = (size_t) t.width * (size_t) t.height;
            g_static_px.assign(cn, 0u);
            g_static_zb.assign(cn, 0xffffu);
            g_static_lit.assign(cn, 0xffffu);
            g_last_full_px.assign(cn, 0u);
            g_static_valid = false;
            g_static_frame = 0;
            g_last_rebuild_frame = 0;
            g_static_pass_next = false;
            g_last_full_ok = false;
            g_dmark.clear();
        }
        if((int) t.width == g_static_w && (int) t.height == g_static_h)
        {
        /* 鏈抚绗竴绗?draw = 甯ч锛氬湪杩欓噷鍐冲畾杩欎竴甯ф槸"甯歌甯?杩樻槸"閲嶅缓甯?锛?
         * 甯歌甯у厛鎶婁笂涓€寮犻潤鎬佸簳鍥捐繛鍚屼袱濂楁繁搴︽暣鍧楄创鍥炪€?*/
        if(g_draw_idx == 0)
        {
            size_t cn = (size_t) t.width * (size_t) t.height;
            g_static_pass = g_static_pass_next;
            g_static_pass_next = false;
            if(g_static_pass && std::getenv("ZCAT_DEBUG_STATIC"))
            {
                int used = 0;
                for(size_t k = 0; k < g_dmark.size(); ++k)
                    if(g_dmark[k].n >= static_min_streak()) ++used;
                std::fprintf(stderr, "[static-rebuild] frame=%d marks=%d used=%d debug=%d\n",
                             g_static_frame, (int) g_dmark.size(), used,
                             std::getenv("ZCAT_DEBUG_STATIC") ? 1 : 0);
            }
            if(!g_static_pass && g_static_px.size() == cn &&
               g_ctx.painter.zbuf_ref().size() == cn && g_ctx.lit_depth.size() == cn)
            {
                std::memcpy(t.pixels, g_static_px.data(), cn * sizeof(uint32_t));
                std::memcpy(g_ctx.painter.zbuf_ref().data(), g_static_zb.data(), cn * sizeof(unsigned short));
                std::memcpy(g_ctx.lit_depth.data(), g_static_lit.data(), cn * sizeof(unsigned short));
                ++g_static_frames;
            }
        }
        static int dbg_n = 0;
        if(std::getenv("ZCAT_DEBUG_STATIC") && dbg_n < 3)
        {
            ++dbg_n;
            std::fprintf(stderr, "[static] mode=%d fb=%u idx=%d pass=%d frame=%d valid=%d marks=%d\n",
                         static_mode(), (unsigned) g_ctx.bound_framebuffer, g_draw_idx,
                         (int) g_static_pass, g_static_frame, (int) g_static_valid, (int) g_dmark.size());
        }
        /* 鐗╀綋"杩欎竴甯ф憜鍦ㄥ摢"蹇呴』鐢ㄦ渶缁堢殑 MVP锛歵dl 鐨?uMVMatrix 甯稿父鍙槸鐩告満
         * 瑙嗗浘鐭╅樀锛?00 鏉￠奔鍏辩敤鍚屼竴涓紝鎸夊畠鍒や細鎶婃暣缇ら奔鍐讳綇銆?*/
        float mvp_buf[16];
        unsigned long long fp = draw_fingerprint(g_ctx.current_program, indices,
                                                 resolve_mvp(*p, mvp_buf));
        int di = g_draw_idx++;
        if((int) g_dmark.size() <= di) g_dmark.resize((size_t) di + 1);
        ZStaticMark &m = g_dmark[di];
        if(g_static_pass)
        {
            if(m.n < static_min_streak()) { ++g_static_skipped; return; }
        }
        else
        {
            if(m.key == fp) { if(m.n < (1 << 28)) ++m.n; }
            else { m.key = fp; m.n = 0; }
            if(g_static_valid && m.n >= static_min_streak()) { ++g_static_skipped; return; }
        }
        }
    }

    /* GL_POINTS锛歓Cat 鍙敾涓夎褰紝杩欓噷鎶婃瘡涓偣鎵╂垚 3px 灞忓箷鍥涜竟褰€?*/
    if(mode == GL_POINTS)
    {
        float mvp[16];
        const float* m = resolve_mvp(*p, mvp);
        if(!m) return;
        GLuint pos_attr = attrib_position(*p);
        for(size_t i = 0; i < indices.size(); ++i)
        {
            float pos[4];
            read_attrib(pos_attr, (int) indices[i], pos);
            float cx = m[0]*pos[0] + m[4]*pos[1] + m[8]*pos[2] + m[12];
            float cy = m[1]*pos[0] + m[5]*pos[1] + m[9]*pos[2] + m[13];
            float cz = m[2]*pos[0] + m[6]*pos[1] + m[10]*pos[2] + m[14];
            float cw = m[3]*pos[0] + m[7]*pos[1] + m[11]*pos[2] + m[15];
            if(cw <= 0.0f) continue;
            float hx = (3.0f / (float) std::max(1, t.width)) * cw;
            float hy = (3.0f / (float) std::max(1, t.height)) * cw;
            float model[3][3] = {{pos[0],pos[1],pos[2]},{pos[0],pos[1],pos[2]},{pos[0],pos[1],pos[2]}};
            float q0[4] = {cx-hx, cy-hy, cz, cw};
            float q1[4] = {cx+hx, cy-hy, cz, cw};
            float q2[4] = {cx+hx, cy+hy, cz, cw};
            float q3[4] = {cx-hx, cy+hy, cz, cw};
            float clip0[3][4] = {{q0[0],q0[1],q0[2],q0[3]},{q1[0],q1[1],q1[2],q1[3]},{q2[0],q2[1],q2[2],q2[3]}};
            float clip1[3][4] = {{q0[0],q0[1],q0[2],q0[3]},{q2[0],q2[1],q2[2],q2[3]},{q3[0],q3[1],q3[2],q3[3]}};
            g_ctx.painter.add_triangle(t, model, clip0, p->color);
            g_ctx.painter.add_triangle(t, model, clip1, p->color);
        }
        g_ctx.painter.flush(t);
        return;
    }

    size_t count = indices.size();
    if(count < 3) return;
    if(std::getenv("ZCAT_DEDICATED_STATS"))
    {
        static int s_dedn = 0;
        if(s_dedn < 400)
        {
            ++s_dedn;
            std::fprintf(stderr, "[zcat-dedicated] prog=%u glsl=%d mode=0x%x n=%zu reason=%s\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0,
                         (unsigned) mode, indices.size(), p->glsl ? "unrouted" : "no-glsl");
        }
    }
    if(generic_on() && generic_dbg())
    {
        static int s_skipdbg = 0;
        if(s_skipdbg < 24)
        {
            ++s_skipdbg;
            std::fprintf(stderr, "[zcat-skip] prog=%u glsl=%d mode=0x%x n=%zu\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0, (unsigned) mode, indices.size());
        }
    }
    if(std::getenv("ZCAT_DEBUG_DRAW"))
        std::fprintf(stderr, "[zcat-draw] mode=0x%x count=%zu textured=%d lit=%d\n",
                     (unsigned) mode, count, 0, 0);

    /* WebGL 椤甸潰澶ч噺浣跨敤 TRIANGLE_STRIP/FAN 鐢诲洓杈瑰舰锛涘唴閮ㄧ粺涓€灞曞紑鎴愪笁瑙掑舰銆?*/
    std::vector<GLuint> tri_indices;
    if(mode == GL_TRIANGLE_STRIP)
    {
        tri_indices.reserve((count - 2) * 3);
        for(size_t i = 2; i < count; ++i)
        {
            if((i & 1) == 0)
            {
                tri_indices.push_back(indices[i - 2]);
                tri_indices.push_back(indices[i - 1]);
            }
            else
            {
                tri_indices.push_back(indices[i - 1]);
                tri_indices.push_back(indices[i - 2]);
            }
            tri_indices.push_back(indices[i]);
        }
    }
    else if(mode == GL_TRIANGLE_FAN)
    {
        tri_indices.reserve((count - 2) * 3);
        for(size_t i = 2; i < count; ++i)
        {
            tri_indices.push_back(indices[0]);
            tri_indices.push_back(indices[i - 1]);
            tri_indices.push_back(indices[i]);
        }
    }
    else tri_indices = indices;
    const std::vector<GLuint> &tris = tri_indices;
    count = tris.size();
    if(count < 3) return;

    /* 璇婃柇锛氭寜绋嬪簭鍙疯烦杩囨煇涓€閬?draw锛圸CAT_SKIP_PROG="37"锛夛紝鐢ㄦ潵鍒ゅ畾鐢婚潰閲屾煇鍧?
     * 鍖哄煙鍒板簳鏄摢涓€閬嶇敾鐨勩€?*/
    if(const char *sk = std::getenv("ZCAT_SKIP_PROG"))
    {
        /* allow a comma separated list: ZCAT_SKIP_PROG="4,47" */
        unsigned want = (unsigned) std::atoi(sk);
        if(want == g_ctx.current_program) return;
        std::string list = sk;
        size_t pos = 0;
        while(pos < list.size())
        {
            size_t comma = list.find(',', pos);
            std::string item = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            if(!item.empty() && (unsigned) std::atoi(item.c_str()) == g_ctx.current_program) return;
            if(comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    GLuint texture = 0;
    bool textured = find_sampler_unit(*p, texture);
    /* 閺堝绨哄Ο鈥崇€烽惈鈧懝鎻掓珤閿涘湏pp5閿涘鎮撻弮鑸垫箒 sampler 閸?`uniform bool textured`閿?     * 閹恒垽鎷＄敮褎濡?textured 鐠佸彞璐?0 閺冭泛绻€妞よ娲栭崚鎵嚱閸忓鍙庨敍灞肩瑝閼宠棄褰ч惇?sampler 閺勵垰鎯佺€涙ê婀妴?*/
    bool use_texture = textured;
    for(const ZUniform &u : p->uniforms)
        if(u.name == "textured" && (u.type == GL_BOOL || u.type == GL_INT))
            use_texture = u.i[0] != 0;
    if(std::getenv("ZCAT_DEBUG_TEXDRAW"))
    {
        static int s_dc = 0;
        if(s_dc < 30)
        {
            ++s_dc;
            auto ct = g_ctx.textures.find(texture);
            std::fprintf(stderr, "[texdraw] %d prog=%u chosen=%u", s_dc, g_ctx.current_program, texture);
            if(ct != g_ctx.textures.end())
            {
                std::fprintf(stderr, "(%dx%d", ct->second.width, ct->second.height);
                if(!ct->second.data.empty())
                    std::fprintf(stderr, " px0=%d,%d,%d", ct->second.data[0], ct->second.data[1],
                                 ct->second.data[2]);
                std::fprintf(stderr, ")");
            }
            for(int uu = 0; uu < 3; ++uu)
            {
                auto bt = g_ctx.textures.find(g_ctx.bound_texture[uu]);
                if(bt == g_ctx.textures.end()) { std::fprintf(stderr, " s%d=-", uu); continue; }
                std::fprintf(stderr, " s%d=%u(%dx%d", uu, g_ctx.bound_texture[uu], bt->second.width,
                             bt->second.height);
                if(!bt->second.data.empty())
                    std::fprintf(stderr, ",%d,%d,%d", bt->second.data[0], bt->second.data[1],
                                 bt->second.data[2]);
                std::fprintf(stderr, ")");
            }
            bool has_cube_sampler = false;
            for(const ZUniform &u : p->uniforms) if(u.type == 0x8B60) has_cube_sampler = true;
            if(has_cube_sampler)
                std::fprintf(stderr, " cube=%d cubebound=%u,%u,%u,%u",
                             (ct != g_ctx.textures.end() && ct->second.is_cube) ? 1 : 0,
                             g_ctx.bound_cube[0], g_ctx.bound_cube[1], g_ctx.bound_cube[2],
                             g_ctx.bound_cube[3]);
            std::fprintf(stderr, " first_idx=%u\n", (unsigned) tris[0]);
        }
    }
    auto tit = g_ctx.textures.find(texture);
    /* tdl 鐢?loadTexture([6 寮犲浘]) 寤哄ぉ绌虹洅鏃讹紝姣忎釜妯″瀷鍚勫缓涓€涓?CubeMap 瀹炰緥锛涘悓涓€缁?
     * URL 鍙湁鍏朵腑涓€涓疄渚嬬湡鎷垮埌鍥撅紝鍏朵綑瀹炰緥姘歌繙鍋滃湪 1脳1 鍗犱綅鍍忕礌 [100,100,255,255]銆?
     * 鐢诲ぉ绌虹洅鏃惰嫢姝ｅソ鎷垮埌鍗犱綅瀹炰緥锛屾暣鐗囧ぉ绌哄氨鏄偅鍧楀崰浣嶇传銆傝繖閲屽湪"闈?<=1 鍍忕礌"鏃?
     * 閫€鍥炲埌绾圭悊浠撳簱閲?闈㈡渶澶?鐨勭珛鏂逛綋璐村浘锛屼唬浠锋瀬灏忋€佹晥鏋滀笌娴忚鍣ㄤ竴鑷淬€?*/
    if(tit != g_ctx.textures.end() && tit->second.is_cube &&
       (tit->second.face_w[0] <= 1 || tit->second.faces[0].empty()))
    {
        GLuint best_id = 0;
        size_t best_w  = 1;
        for(const auto &kv : g_ctx.textures)
            if(kv.second.is_cube && kv.second.face_w[0] > best_w)
            {
                best_w  = kv.second.face_w[0];
                best_id = kv.first;
            }
        if(best_id)
        {
            texture = best_id;
            tit     = g_ctx.textures.find(texture);
            if(std::getenv("ZCAT_DEBUG_CUBE"))
                std::fprintf(stderr, "[cube-fallback] prog=%u -> tex=%u face=%zu\n",
                             g_ctx.current_program, best_id, best_w);
        }
    }
    if(std::getenv("ZCAT_DEBUG_TEXSEL"))
    {
        static std::vector<GLuint> s_seen;
        if(std::find(s_seen.begin(), s_seen.end(), g_ctx.current_program) == s_seen.end())
        {
            s_seen.push_back(g_ctx.current_program);
            std::fprintf(stderr, "[texsel] prog=%u chosen=%u", g_ctx.current_program, texture);
            if(tit != g_ctx.textures.end())
            {
                const ZTexture &tt = tit->second;
                std::fprintf(stderr, " %dx%d cube=%d", tt.width, tt.height, tt.is_cube ? 1 : 0);
                if(!tt.is_cube && !tt.data.empty())
                    std::fprintf(stderr, " px0=%d,%d,%d,%d", tt.data[0], tt.data[1], tt.data[2],
                                 tt.data.size() > 3 ? tt.data[3] : 255);
            }
            for(const ZUniform &u : p->uniforms)
                if(u.type == 0x8B5E || u.type == 0x8B60)
                    std::fprintf(stderr, " [%s unit=%d %s]", u.name.c_str(), u.i[0],
                                 u.type == 0x8B60 ? "cube" : "2d");
            for(int uu = 0; uu < 4; ++uu)
            {
                auto bt = g_ctx.textures.find(g_ctx.bound_texture[uu]);
                if(bt == g_ctx.textures.end()) continue;
                const ZTexture &bt2 = bt->second;
                std::fprintf(stderr, " slot%d=%u (%dx%d", uu, g_ctx.bound_texture[uu], bt2.width, bt2.height);
                if(!bt2.data.empty()) std::fprintf(stderr, " px0=%d,%d,%d", bt2.data[0], bt2.data[1], bt2.data[2]);
                std::fprintf(stderr, ")");
            }
            std::fprintf(stderr, "\n");
        }
    }
    if(std::getenv("ZCAT_DEBUG_CUBE"))
    {
        static std::vector<GLuint> s_seen;
        if(std::find(s_seen.begin(), s_seen.end(), g_ctx.current_program) == s_seen.end())
        {
            s_seen.push_back(g_ctx.current_program);
            int cube_u = 0;
            for(const ZUniform &u : p->uniforms) if(u.type == 0x8B60) { cube_u = u.i[0]; break; }
            std::fprintf(stderr, "[cube-draw] prog=%u textured=%d use_tex=%d tex=%u found=%d is_cube=%d size=%dx%d cubeUnit=%d boundAtUnit=%u\n",
                         g_ctx.current_program, textured ? 1 : 0, use_texture ? 1 : 0, texture,
                         tit != g_ctx.textures.end() ? 1 : 0,
                         (tit != g_ctx.textures.end() && tit->second.is_cube) ? 1 : 0,
                         tit != g_ctx.textures.end() ? tit->second.width : 0,
                         tit != g_ctx.textures.end() ? tit->second.height : 0,
                         cube_u, g_ctx.bound_texture[cube_u < 0 || cube_u > 7 ? 0 : cube_u]);
        }
    }
    if(std::getenv("ZCAT_DEBUG_TEX"))
    {
        std::fprintf(stderr, "[zcat-tex] prog=%u uniforms=%zu textured=%d texture=%u", g_ctx.current_program, p->uniforms.size(), textured ? 1 : 0, texture);
        if(tit != g_ctx.textures.end()) std::fprintf(stderr, " texsize=%dx%d", tit->second.width, tit->second.height);
        for(const ZUniform &u : p->uniforms)
            std::fprintf(stderr, " %s(type=0x%x,i=%d,f=%.2f)", u.name.c_str(), (unsigned) u.type, u.i[0], u.f[0]);
        std::fprintf(stderr, "\n");
    }
    float gain = 1.0f;
    for(const ZUniform &u : p->uniforms)
        if(u.name == "gain" && (u.type == GL_FLOAT || u.type == GL_FLOAT_VEC4)) gain = u.f[0];
    bool tdl_lit = p->c_tdl_lit >= 0 ? p->c_tdl_lit == 1 : program_tdl_lit(*p);
    bool env_reflect_prog = !tdl_lit && (p->c_env_reflect >= 0 ? p->c_env_reflect == 1 : program_env_reflect(*p));
    bool lit = (p->c_point_light >= 0 ? p->c_point_light == 1 : program_point_light(*p)) || tdl_lit || env_reflect_prog;
    /* columns 的阴影：写入 pass 逐像素打包深度，读取 pass 解包比较 */
    const bool shadow_write_prog = p->c_shadow_write >= 0 ? p->c_shadow_write == 1 : program_shadow_write(*p);
    const bool shadow_read_prog = p->c_shadow_read >= 0 ? p->c_shadow_read == 1 : program_shadow_read(*p);
    const float *shadow_light_vp = shadow_read_prog ? find_mat4(*p, {"lightViewProjection"}) : nullptr;
    const ZTexture *shadow_tex = nullptr;
    if(shadow_read_prog)
    {
        int unit = -1;
        for(const ZUniform &u : p->uniforms)
            if(u.name.find("depthSampler") != std::string::npos && u.type == 0x8B5E) unit = u.i[0];
        if(unit >= 0 && unit < 32 && g_ctx.bound_texture[unit] != 0)
        {
            auto ti = g_ctx.textures.find(g_ctx.bound_texture[unit]);
            if(ti != g_ctx.textures.end()) shadow_tex = &ti->second;
        }
        if(std::getenv("ZCAT_DEDICATED_STATS"))
    {
        static int s_dedn = 0;
        if(s_dedn < 400)
        {
            ++s_dedn;
            std::fprintf(stderr, "[zcat-dedicated] prog=%u glsl=%d mode=0x%x n=%zu reason=%s\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0,
                         (unsigned) mode, indices.size(), p->glsl ? "unrouted" : "no-glsl");
        }
    }
    if(generic_on() && generic_dbg())
    {
        static int s_skipdbg = 0;
        if(s_skipdbg < 24)
        {
            ++s_skipdbg;
            std::fprintf(stderr, "[zcat-skip] prog=%u glsl=%d mode=0x%x n=%zu\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0, (unsigned) mode, indices.size());
        }
    }
    if(std::getenv("ZCAT_DEBUG_DRAW"))
            std::fprintf(stderr, "[shadow-read] light_vp=%d tex=%dx%d unit=%d\n",
                         shadow_light_vp ? 1 : 0, shadow_tex ? shadow_tex->width : 0,
                         shadow_tex ? shadow_tex->height : 0, unit);
    }
    if(std::getenv("ZCAT_DEDICATED_STATS"))
    {
        static int s_dedn = 0;
        if(s_dedn < 400)
        {
            ++s_dedn;
            std::fprintf(stderr, "[zcat-dedicated] prog=%u glsl=%d mode=0x%x n=%zu reason=%s\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0,
                         (unsigned) mode, indices.size(), p->glsl ? "unrouted" : "no-glsl");
        }
    }
    if(generic_on() && generic_dbg())
    {
        static int s_skipdbg = 0;
        if(s_skipdbg < 24)
        {
            ++s_skipdbg;
            std::fprintf(stderr, "[zcat-skip] prog=%u glsl=%d mode=0x%x n=%zu\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0, (unsigned) mode, indices.size());
        }
    }
    if(std::getenv("ZCAT_DEBUG_DRAW"))
        std::fprintf(stderr, "[zcat-draw2] lit=%d textured=%d use_tex=%d prog=%u uniforms=%zu\n",
                     lit ? 1 : 0, textured ? 1 : 0, use_texture ? 1 : 0,
                     g_ctx.current_program, p->uniforms.size());
    if(std::getenv("ZCAT_DEBUG_UNI"))
    {
        static int s_uni_logs = 0;
        if(s_uni_logs++ < 6)
        {
            std::fprintf(stderr, "[zcat-uni] prog=%u n=%zu", g_ctx.current_program, p->uniforms.size());
            for(const ZUniform &u : p->uniforms)
                std::fprintf(stderr, " %s(type=0x%x i=%d f=%.3f)", u.name.c_str(), (unsigned) u.type, u.i[0], u.f[0]);
            std::fprintf(stderr, "\n");
        }
    }
    GLuint pos_attr = attrib_position(*p);
    GLuint normal_attr = attrib_for_role(*p, "normal", 1);
    GLuint uv_attr = attrib_for_role(*p, "uv", 1);
    GLuint color_attr = attrib_for_role(*p, "color", 0xFFFFFFFFu);

    /* 实例化变换：positionOffset(vec3) + quaternion(vec4)，两者都是 divisor=1 的实例属性。
     * 只在这两个属性都存在时才启用，普通 draw 完全不受影响。 */
    g_inst_xform_on = false;
    if(g_ctx.instance_count > 1)
    {
        GLuint off_attr  = attrib_exact(*p, "positionOffset");
        if(off_attr == 0xFFFFFFFFu) off_attr = attrib_exact(*p, "a_positionOffset");
        GLuint quat_attr = attrib_exact(*p, "quaternion");
        if(quat_attr == 0xFFFFFFFFu) quat_attr = attrib_exact(*p, "a_quaternion");
        if(off_attr != 0xFFFFFFFFu && quat_attr != 0xFFFFFFFFu)
        {
            float off[4] = {0, 0, 0, 0}, quat[4] = {0, 0, 0, 1};
            read_attrib(off_attr, 0, off);
            read_attrib(quat_attr, 0, quat);
            g_inst_pos_attr = pos_attr;
            g_inst_off[0] = off[0];
            g_inst_off[1] = off[1];
            g_inst_off[2] = off[2];
            g_inst_quat[0] = quat[0];
            g_inst_quat[1] = quat[1];
            g_inst_quat[2] = quat[2];
            g_inst_quat[3] = quat[3];
            g_inst_xform_on = true;
            if(std::getenv("ZCAT_DEBUG_INST"))
            {
                static int s_inst = 0;
                if(s_inst++ < 12)
                    std::fprintf(stderr,
                                 "[inst] prog=%u inst=%d/%d pos=%u off=(%.2f,%.2f,%.2f) q=(%.2f,%.2f,%.2f,%.2f)\n",
                                 g_ctx.current_program, g_inst_current, g_ctx.instance_count, pos_attr,
                                 (double) g_inst_off[0], (double) g_inst_off[1], (double) g_inst_off[2],
                                 (double) g_inst_quat[0], (double) g_inst_quat[1], (double) g_inst_quat[2],
                                 (double) g_inst_quat[3]);
            }
        }
    }
    bool has_normal_attr = false;
    bool has_uv_attr = false;
    for(const ZActiveAttrib &a : active_attribs(*p))
    {
        if(a.name.find("normal") != std::string::npos) has_normal_attr = true;
        if(a.name == "texCoord" || a.name == "uv" || a.name == "a_texCoord" ||
           a.name == "aTexCoord" || a.name.find("texcoord") != std::string::npos ||
           a.name.find("TexCoord") != std::string::npos) has_uv_attr = true;
    }
    if(!lit && !use_texture && !attrib_enabled(color_attr) &&
       has_normal_attr && attrib_enabled(normal_attr)) lit = true;
    if(std::getenv("ZCAT_DEBUG_ATTR"))
    {
        static int s_attr_logs = 0;
        if(s_attr_logs++ < 4)
        {
            std::fprintf(stderr, "[zcat-attr] pos=%u color=%u color_enabled=%d\n",
                         pos_attr, color_attr, attrib_enabled(color_attr) ? 1 : 0);
            for(const ZActiveAttrib &a : active_attribs(*p))
                std::fprintf(stderr, "[zcat-attr]   active %s loc=%d type=0x%x\n",
                             a.name.c_str(), a.location, (unsigned) a.type);
        }
    }
    const float *mm = uniform_matrix(*p, "mm");
    float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    if(!mm) mm = identity;
    float mvp_buf[16];
    const float *mvp = resolve_mvp(*p, mvp_buf);
    bool has_mvp = mvp != nullptr;
    if(!mvp) mvp = identity;
    /* Zdog 妯″紡涓嬶紝Aquarium 鐨勯奔涓嶅啀璐寸汗鐞嗭紝鐩存帴鐢ㄥ渾鏌?鍦嗛敟+涓夎灏鹃硩閲嶅缓銆?*/
    /* 鐢诲绠楁硶妯″紡涓嬮奔涔熷繀椤昏蛋妞渾鍧楋細鍙鐣欎竴鏉′笁瑙掑垎鏀湪鐢伙紝甯ф湯缁熶竴鎺掑簭灏辩涓?
     * 浣忓畠鍜屽潡鐨勫墠鍚庡叧绯伙紝閬尅绔嬪埢閿欎贡銆?*/
    if(zdog_mode() && !zdog_defer_mode() && has_mvp && is_fish_program(*p) && !std::getenv("ZCAT_NO_FISH"))
    {
        if(std::getenv("ZCAT_DEBUG_FISH"))
        {
            static int s_fish_draws = 0;
            if(s_fish_draws++ < 20)
                std::fprintf(stderr, "[zcat-fishdraw] prog=%u idx=%zu seed=%u\n",
                             g_ctx.current_program, indices.size(), g_zdog_object_seed);
        }
        zdog_draw_fish(mvp, t, g_zdog_object_seed);
        return;
    }
    /* 闈為奔鐨?3D 鐗╀綋锛氭寜灞忓箷浣嶇疆鎶婁笁瑙掑舰鍒嗗埌鏈€澶?4 绨囷紝姣忕皣鍙栧嚫鍖呭～涓€涓ぇ鑹插潡銆?
     * 杩欐牱鏃㈡妸鍑犱竾涓夎褰㈠帇鎴愬嚑鐧句釜澶氳竟褰紝鍙堜笉浼氭妸鏁存潯鑸?鐝婄憵鎶规垚涓€鍧椼€?*/
    if(zdog_mode() && has_mvp && attrib_enabled(pos_attr))
    {
        if(std::getenv("ZCAT_NO_HULL")) return;
        /* 澶╃┖鐩掔殑鍏釜闈細鍚勮嚜閾轰竴娆″睆锛屾嫾璧锋潵灏辨槸鏂滃悜鑹插甫锛?
         * Zdog 涓嬬洿鎺ヨ烦杩囷紝淇濈暀 clear color 浣滀负绾壊鑳屾櫙銆?*/
        for(const ZUniform &u : p->uniforms)
            if(u.type == 0x8B60) return;
        int vx = t.viewport[0], vy = t.viewport[1];
        int vw = t.viewport[2], vh = t.viewport[3];
        if(vw <= 0) { vw = t.width; vx = 0; }
        if(vh <= 0) { vh = t.height; vy = 0; }
        /* 璇箟鍩哄厓鐨勫垎绫讳緷鎹細杩欎釜 draw 鐨勯《鐐瑰湪鐗╀綋绌洪棿鐨勪笁杞磋法搴︺€?*/
        float vmin[3] = {1e18f, 1e18f, 1e18f};
        float vmax[3] = {-1e18f, -1e18f, -1e18f};
        bool vmin_ok = false;
        /* 椤剁偣鎶芥牱銆傚舰鐘跺眰瑕佺殑鍙槸"妞渾涓績 + 杞村悜 + 闀跨煭杞?锛屼笉闇€瑕佽疆寤撶簿搴︼細
         * 涓€涓?draw 鍧囧寑鎶?64 涓笁瑙掞紙192 涓偣锛夊氨瓒冲鎶婁簩闃剁煩浼板噯锛屽叾浣欎笁瑙掔殑
         * read_attrib 涓?MVP 鍙樻崲鏁存璺宠繃 鈥斺€?姣忓抚 17 涓囬《鐐归噷鑳界渷鎺夌殑灏辨槸杩欎節鎴愩€?
         * 鎶芥牱鍙檷姣忓潡鐨勭簿搴︼紝涓嶆敼鍙樺潡鏁帮紙grid 浠嶆寜鍘熷涓夎鏁板喅瀹氾級銆?
         * 瀹炴祴 64 妗ｏ細raster 21.4 鈫?17.9ms锛岄奔涓庣強鐟氫粛鍙鲸锛涢檷鍒?32 鍐嶇渷 2ms锛?
         * 浣嗛奔浼氱缉鎴愬皬鐐癸紝鏁呭彇 64銆?*/
        int ntris = (int) (indices.size() / 3);
        int vsmp = 64;
        if(const char *e = std::getenv("ZCAT_ZDOG_VSMP"))
        {
            int v = std::atoi(e);
            if(v >= 0 && v <= 4096) vsmp = v;
        }
        int step = 1;
        if(vsmp > 0 && ntris > vsmp) step = (ntris + vsmp - 1) / vsmp;
        if(zdog_prim_mode()) step = 1;   /* 鐩掑瓙鍩哄厓瑕佸噯鍖呭洿鐩掞紝涓嶆娊鏍?*/
        if(std::getenv("ZCAT_DEBUG_VSMP"))
        {
            static int s_vs = 0;
            if(s_vs++ < 40)
                std::fprintf(stderr, "[zcat-vsmp] prog=%u ntris=%d step=%d kept~%d\n",
                             g_ctx.current_program, ntris, step, (ntris + step - 1) / step);
        }
        std::vector<ZdogTri> tris;
        tris.reserve(ntris / step + 2);
        /* 姣忎釜鎶芥牱涓夎璁颁笅瀹冨湪绱㈠紩缂撳啿閲岀殑鍘熷缂栧彿锛氱墿浣撳垎娈垫槸鎸夊畬鏁寸储寮曠畻鐨勶紝
         * 闈犺繖涓紪鍙锋妸"鐗╀綋"鍥炲～鍒版娊鏍蜂笁瑙掍笂銆?*/
        std::vector<int> tri_src;
        tri_src.reserve(ntris / step + 2);
        for(int ti = 0; ti < ntris; ti += step)
        {
            size_t i = (size_t) ti * 3;
            ZdogTri tr;
            int got = 0;
            float wsum = 0.0f;
            for(int k = 0; k < 3; ++k)
            {
                float pos[4];
                read_attrib(pos_attr, (int) indices[i + (size_t) k], pos);
                if(std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]))
                {
                    for(int a3 = 0; a3 < 3; ++a3)
                    {
                        vmin[a3] = std::min(vmin[a3], pos[a3]);
                        vmax[a3] = std::max(vmax[a3], pos[a3]);
                    }
                    vmin_ok = true;
                }
                float cx = mvp[0]*pos[0] + mvp[4]*pos[1] + mvp[8]*pos[2] + mvp[12];
                float cy = mvp[1]*pos[0] + mvp[5]*pos[1] + mvp[9]*pos[2] + mvp[13];
                float cz = mvp[2]*pos[0] + mvp[6]*pos[1] + mvp[10]*pos[2] + mvp[14];
                float cw = mvp[3]*pos[0] + mvp[7]*pos[1] + mvp[11]*pos[2] + mvp[15];
                if(cw <= 1e-5f) break;
                if(!(std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz) && std::isfinite(cw)))
                {
                    if(std::getenv("ZCAT_DEBUG_NAN"))
                    {
                        static int s_nan = 0;
                        if(s_nan++ < 6)
                        {
                            std::fprintf(stderr,
                                         "[zcat-nan] prog=%u attr=%u pos=%.3f,%.3f,%.3f,%.3f w=%.3f\n",
                                         g_ctx.current_program, pos_attr, (double) pos[0],
                                         (double) pos[1], (double) pos[2], (double) pos[3],
                                         (double) cw);
                            std::fprintf(stderr, "[zcat-nan] mvp=%.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f\n",
                                         (double) mvp[0], (double) mvp[1], (double) mvp[2], (double) mvp[3],
                                         (double) mvp[4], (double) mvp[5], (double) mvp[6], (double) mvp[7],
                                         (double) mvp[8], (double) mvp[9], (double) mvp[10], (double) mvp[11],
                                         (double) mvp[12], (double) mvp[13], (double) mvp[14], (double) mvp[15]);
                        }
                    }
                    break;
                }
                float nx, ny;
                float clip[4] = {cx, cy, cz, cw};
                zdog_ndc(clip, nx, ny);
                ZdogPt pt;
                pt.x = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
                pt.y = (float) t.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
                pt.z = cz / cw;
                if(pt.x < -8.0f || pt.x > (float) t.width + 8.0f ||
                   pt.y < -8.0f || pt.y > (float) t.height + 8.0f)
                    break;
                tr.p[k] = pt;
                tr.o[k].x = pos[0];
                tr.o[k].y = pos[1];
                tr.o[k].z = pos[2];
                if(attrib_enabled(uv_attr))
                {
                    float uv[4] = {0, 0, 0, 0};
                    read_attrib(uv_attr, (int) indices[i + (size_t) k], uv);
                    tr.uv[k][0] = uv[0];
                    tr.uv[k][1] = uv[1];
                    tr.has_uv = true;
                }
                else tr.has_uv = false;
                wsum += cw;
                ++got;
            }
            if(got < 3) continue;
            tr.cw = wsum / 3.0f;
            tr.cx = (tr.p[0].x + tr.p[1].x + tr.p[2].x) / 3.0f;
            tr.cy = (tr.p[0].y + tr.p[1].y + tr.p[2].y) / 3.0f;
            tr.cz = (tr.p[0].z + tr.p[1].z + tr.p[2].z) / 3.0f;
            tris.push_back(tr);
            tri_src.push_back(ti);
        }
        if(tris.empty()) return;

        float mincx = 1e9f, maxcx = -1e9f, mincy = 1e9f, maxcy = -1e9f;
        for(const ZdogTri &tr : tris)
        {
            for(int k = 0; k < 3; ++k)
            {
                mincx = std::min(mincx, tr.p[k].x); maxcx = std::max(maxcx, tr.p[k].x);
                mincy = std::min(mincy, tr.p[k].y); maxcy = std::max(maxcy, tr.p[k].y);
            }
        }
        /* 鍒嗙皣瀵嗗害鎸?鍘熷涓夎鏁?瀹氾紝涓庢娊鏍峰墠鐨勫潡鏁颁繚鎸佷竴鑷达紝鎶芥牱涓嶆敼鍙樿鎰熺粨鏋勩€?*/
        int grid = ntris > 160 ? 6 : (ntris > 36 ? 4 : (ntris > 12 ? 2 : 1));
        /* 褰㈢姸灞傝鐨勬槸"瀵ュ鍑犱釜鍦?锛氫竴涓?draw 鑷冲 4脳4 鍧楄壊锛屽埆鍐嶅線涓婂垏纰庛€?*/
        if(zdog_blob_mode() && grid > 4) grid = 4;
        /* 鍒嗙皣瀵嗗害鍙互澶栭儴鍘嬶細ZCAT_ZDOG_GRID=1 灏辨槸"姣忎釜 draw 鍙嚭涓€涓き鍦嗗潡"锛?
         * 涔熷氨鏄嬁 draw 杈圭晫褰撶墿浣撹涔夎竟鐣屻€傜敤鏉ラ噺"鍧楁暟 鈫?鍏夋爡鑰楁椂"鐨勬枩鐜囥€?*/
        {
            const char *gv = std::getenv("ZCAT_ZDOG_GRID");
            int g = gv ? std::atoi(gv) : 0;
            if(g >= 1 && g <= 8) grid = g;
        }
        /* 鍦嗗害鍒ゆ嵁锛氳繖涓€ draw 鐨勬姇褰变簯濡傛灉"鏂广€佹弧銆佷笉澶墎"锛屽畠灏辨槸涓€涓悆/鍦嗕笜锛?
         * 鏁村潡鍘嬫垚涓€涓甫鏄庢殫鐨勫渾 鈥斺€?杩欐鏄?Zdog 鐢荤悆浣撶殑鍋氭硶銆?
         * 瑕嗙洊鐜囩敤"涓夎褰㈡姇褰遍潰绉箣鍜?/ 鍖呭洿鐩掗潰绉?浼帮細鐞冪殑杞粨绾﹀崰澶栨帴鏂规 78%锛?
         * 韬虹潃鐪嬬殑闀挎柟浣撲篃鎺ヨ繎锛屼絾闀挎潯锛堟鏉嗐€佽埞浣擄級浼氳闀垮姣旀尅鎺夛紝浠嶆棫鍒嗙皣銆?*/
        if(zdog_blob_mode() && (int) tris.size() >= 8)
        {
            double sum_a = 0.0;
            for(const ZdogTri &tr : tris)
            {
                float e1x = tr.p[1].x - tr.p[0].x, e1y = tr.p[1].y - tr.p[0].y;
                float e2x = tr.p[2].x - tr.p[0].x, e2y = tr.p[2].y - tr.p[0].y;
                sum_a += 0.5 * std::fabs((double) (e1x * e2y - e1y * e2x));
            }
            float bw = std::max(1.0f, maxcx - mincx), bh = std::max(1.0f, maxcy - mincy);
            float cover  = (float) (sum_a / ((double) bw * (double) bh));
            float aspect = bw / bh;
            bool roundish = cover > 0.45f && aspect > 0.68f && aspect < 1.47f;
            if(roundish)
            {
                grid = 1;
                if(std::getenv("ZCAT_DEBUG_ROUND"))
                {
                    static int s_round = 0;
                    if(s_round++ < 40)
                        std::fprintf(stderr, "[zcat-round] prog=%u tris=%zu cover=%.2f aspect=%.2f box=%.0fx%.0f\n",
                                     g_ctx.current_program, tris.size(), cover, aspect, bw, bh);
                }
            }
        }
        if(std::getenv("ZCAT_DEBUG_HULL2") &&
           (maxcx - mincx) * (maxcy - mincy) >
           (float) t.width * (float) t.height * 0.25f)
        {
            float dz = 0.0f;
            for(const ZdogTri &tr : tris) dz += tr.cz;
            dz /= (float) tris.size();
            std::fprintf(stderr, "[zcat-hullbig] tris=%d box=%.0fx%.0f z=%.2f\n",
                         (int) tris.size(), (float) (maxcx - mincx),
                         (float) (maxcy - mincy), dz);
        }
        float drawz = 0.0f;
        for(const ZdogTri &tr : tris) drawz += tr.cz;
        drawz /= (float) tris.size();
        (void) drawz;
        float spanx = maxcx - mincx, spany = maxcy - mincy;
        if(std::getenv("ZCAT_DEBUG_BIGDRAW") &&
           ((maxcx - mincx) > (float) t.width * 0.40f || (maxcy - mincy) > (float) t.height * 0.40f))
        {
            static int s_bigd = 0;
            if(s_bigd++ < 80)
                std::fprintf(stderr, "[zcat-bigdraw] prog=%u tris=%zu drawcalls_box=%.0f,%.0f-%.0f,%.0f\n",
                             g_ctx.current_program, tris.size(), (float) mincx, (float) mincy,
                             (float) maxcx, (float) maxcy);
        }
        if(spanx < 1e-3f) spanx = 1.0f;
        if(spany < 1e-3f) spany = 1.0f;
        int nb = grid * grid;
        std::vector<ZdogPt> bucket[64];
        float bz[64] = {0};
        int bn[64] = {0};
        if(zdog_decomp_mode())
        {
            /* 閫氱敤鎷嗚В鍣細涓嶅啀鎸夊睆骞曠綉鏍煎垏锛岃€屾槸娌挎湰 draw 鐨勪富杞存妸鐐归泦鍒嗘垚鑻ュ共娈碉紝
             * 姣忔鍗曠嫭鍘嬫垚涓€涓舰鐘讹紙澶嶇敤 blob 鐨勬き鍦嗘嫙鍚堬級銆傞暱鐨勭墿浣撳洜姝よ兘鍒嗗嚭閮ㄤ欢 鈥斺€?
             * 鑸逛綋浼氳鍒囨垚鍑犳銆佹鏉嗙嫭鍗犱竴娈点€佹捣钘绘部鑼庡垎鎴愪袱涓夋埅锛岃€屼笉鏄暣浣撹
             * 涓€涓き鍦嗗悶鎺夈€傛鏁扮敱"娌夸富杞磋法搴?: 鍨傜洿璺ㄥ害"鍐冲畾锛屾渶澶?6 娈点€?*/
            size_t na = tris.size() * 3;
            if(na < 3) return;
            double mx = 0.0, my = 0.0;
            for(const ZdogTri &tr : tris)
                for(int k = 0; k < 3; ++k) { mx += tr.p[k].x; my += tr.p[k].y; }
            mx /= (double) na; my /= (double) na;
            double sxx = 0.0, sxy = 0.0, syy = 0.0;
            for(const ZdogTri &tr : tris)
                for(int k = 0; k < 3; ++k)
                {
                    double dx = (double) tr.p[k].x - mx, dy = (double) tr.p[k].y - my;
                    sxx += dx * dx; sxy += dx * dy; syy += dy * dy;
                }
            sxx /= (double) na; sxy /= (double) na; syy /= (double) na;
            float theta = (float) (0.5 * std::atan2(2.0 * sxy, sxx - syy));
            float ux = std::cos(theta), uy = std::sin(theta);
            float tmin = 1e9f, tmax = -1e9f, vabs = 0.0f;
            for(const ZdogTri &tr : tris)
                for(int k = 0; k < 3; ++k)
                {
                    float dx = tr.p[k].x - (float) mx, dy = tr.p[k].y - (float) my;
                    float tt = dx * ux + dy * uy;
                    float vv = -dx * uy + dy * ux;
                    tmin = std::min(tmin, tt); tmax = std::max(tmax, tt);
                    vabs = std::max(vabs, std::fabs(vv));
                }
            float tspan = tmax - tmin;
            float vspan = 2.0f * std::max(0.5f, vabs);
            int nseg = 1 + (int) std::floor(std::max(0.0f, tspan / (vspan * 1.6f)));
            nseg = std::max(1, std::min(6, nseg));
            int maxb = std::min(64, nseg);
            for(const ZdogTri &tr : tris)
            {
                int seg = 0;
                if(tspan > 1e-4f)
                    seg = (int) (((tr.cx - (float) mx) * ux + (tr.cy - (float) my) * uy - tmin) /
                                 tspan * (float) maxb);
                seg = std::max(0, std::min(maxb - 1, seg));
                for(int k = 0; k < 3; ++k) bucket[seg].push_back(tr.p[k]);
                bz[seg] += tr.cz;
                ++bn[seg];
            }
            nb = maxb;
        }
        else
        {
        for(const ZdogTri &tr : tris)
        {
            int gx = (int) ((tr.cx - mincx) / spanx * (float) grid);
            int gy = (int) ((tr.cy - mincy) / spany * (float) grid);
            gx = std::max(0, std::min(grid - 1, gx));
            gy = std::max(0, std::min(grid - 1, gy));
            int bi = gx + gy * grid;
            for(int k = 0; k < 3; ++k) bucket[bi].push_back(tr.p[k]);
            bz[bi] += tr.cz;
            ++bn[bi];
        }
        }
        unsigned char rgb[3] = {190, 190, 190};
        GLuint hull_tex = 0;
        const ZTexture *drawtex = nullptr;
        if(find_sampler_unit(*p, hull_tex))
        {
            auto htc = g_ctx.textures.find(hull_tex);
            if(htc != g_ctx.textures.end())
            {
                /* 鐜鐗╀綋鍙栨湰 draw 瀹為檯鐢ㄥ埌鐨?UV 鍖哄煙骞冲潎鑹诧紝鑰屼笉鏄暣寮犺创鍥惧钩鍧囪壊銆?
                 * 鍚屼竴寮?atlas 涓婄殑鑸广€佺煶澶淬€佹煴瀛愩€佹捣鑽夊洜姝よ兘鍚勮嚜鎷垮埌涓嶅悓棰滆壊銆?*/
                unsigned char fc[4] = {190, 190, 190, 255};
                const ZTexture &tex = htc->second;
                drawtex = &tex;
                float alpha_avg = 1.0f;
                if(attrib_enabled(uv_attr) && tex.width > 0 && tex.height > 0)
                {
                    double sum[3] = {0, 0, 0};
                    double asum = 0.0;
                    long n = 0, an = 0;
                    for(size_t ii = 0; ii < indices.size(); ++ii)
                    {
                        float uv[4] = {0, 0, 0, 0};
                        read_attrib(uv_attr, (int) indices[ii], uv);
                        float uu = uv[0] - std::floor(uv[0]);
                        float vv = uv[1] - std::floor(uv[1]);
                        int sx = (int) (uu * (float) (tex.width - 1));
                        int sy = (int) ((1.0f - vv) * (float) (tex.height - 1));
                        sx = std::max(0, std::min(tex.width - 1, sx));
                        sy = std::max(0, std::min(tex.height - 1, sy));
                        size_t at = ((size_t) sy * (size_t) tex.width + (size_t) sx) * 4;
                        if(at + 3 >= tex.data.size()) continue;
                        asum += (double) tex.data[at + 3];
                        ++an;
                        if(tex.data[at + 3] < 12) continue;
                        for(int c = 0; c < 3; ++c) sum[c] += tex.data[at + (size_t) c];
                        ++n;
                    }
                    if(an > 0) alpha_avg = (float) (asum / (double) an) / 255.0f;
                    if(n > 0)
                    {
                        fc[0] = (unsigned char) std::min(255.0, sum[0] / (double) n);
                        fc[1] = (unsigned char) std::min(255.0, sum[1] / (double) n);
                        fc[2] = (unsigned char) std::min(255.0, sum[2] / (double) n);
                    }
                    else texture_flat_color(tex, fc);
                }
                else texture_flat_color(tex, fc);
                /* 骞冲潎 alpha 鍙仛缁熻锛氫綆鍒板嚑涔庡叏閫忔槑鐨勮创鍥炬墠璺宠繃锛?
                 * 闃堝€间笉鑳介珮锛屽惁鍒欐捣鑽夎繖绫烩€滃甫閫忔槑杈圭紭鐨勫崱鐗団€濅細鏁寸墖娑堝け銆?*/
                if(alpha_avg < 0.001f) return;
                rgb[0] = (unsigned char) std::min(255.0f, (float) fc[0] * 1.02f);
                rgb[1] = (unsigned char) std::min(255.0f, (float) fc[1] * 1.02f);
                rgb[2] = (unsigned char) std::min(255.0f, (float) fc[2] * 1.02f);
            }
            else
            {
                /* 閲囨牱浜嗚创鍥句絾鎴戜滑杩欒竟娌℃湁瀹冪殑鍍忕礌锛堟覆鏌撶洰鏍?绂诲睆绾圭悊绛夛級锛?
                 * 鎷夸笉鍒伴鑹插氨涓嶈纭敾鎴愪竴鍧ㄧ伆鍧楋紝鐩存帴璺宠繃杩欎釜 draw銆?*/
                return;
            }
        }
        else if(!zdog_vertex_color(*p, indices, rgb))
        {
            zdog_vivid(p->color[0], p->color[1], p->color[2], g_zdog_object_seed, rgb);
        }
        /* 閫氱敤鑳屾櫙澶勭悊锛氬嚑鍧椾笁瑙掑舰灏遍摵婊″ぇ鍗婁釜瑙嗗彛銆佹垨鍙í閾哄湪鐢婚潰涓婂崐閮ㄧ殑骞崇墖锛?
         * 閫氬父鏄ぉ绌?姘撮潰/杩滄櫙甯?鍏ㄥ睆鍚庡鐞嗛潰銆備笉鍐嶆妸瀹冪敾鎴愪竴涓彲鑳芥鎺夌殑澶氳竟褰紝
         * 鑰屾槸姣忓抚绗竴娆￠亣鍒版椂鐢ㄥ畠鐨勫钩鍧囪壊閾烘弧鏁村睆褰撳簳鑹诧紝涔嬪悗鐨勮儗鏅澘涓€寰嬭烦杩囥€?
         * 杩欐牱浠讳綍鍦烘櫙閮藉緱鍒扳€滃ぇ闈㈢Н骞虫秱搴曡壊鈥濓紝涔熶笉浼氬嚭鐜扮洊浣忓ぉ绌虹殑鏂滀笁瑙掋€?*/
        {
            float cover = (float) ((maxcx - mincx) * (maxcy - mincy)) /
                          ((float) std::max(1, t.width) * (float) std::max(1, t.height));
            /* 鍙湁"妯甫褰?鐨勫钩鐗囨墠绠楄儗鏅紙瀹?> 3 鍊嶉珮锛屼笖璐村湪涓婂崐灞忥級銆?
             * 鏃╁厛鍙湅瀹藉害锛屼細鎶婇〉闈富浣擄紙hello-webgl 閭ｄ釜鍗犲崐涓敾甯冪殑澶т笁瑙掑舰锛?
             * 涓€璧峰綋鑳屾櫙璺宠繃锛屾暣椤靛彧鍓╅粦搴曘€?*/
            bool wide_band = maxcy < (float) t.height * 0.55f &&
                             (maxcx - mincx) > (float) t.width * 0.08f &&
                             (maxcx - mincx) > (maxcy - mincy) * 3.0f;
            /* 椤甸潰涓讳綋甯稿父灏辨槸"涓€涓崰婊＄敾闈㈢殑澶т笁瑙掑舰"锛坔ello-webgl 灏辨槸锛夛紝
             * 鍗曠湅瑕嗙洊鐜囦細鎶婂畠褰撹儗鏅澘鍒犳帀锛屾暣椤靛彧鍓╅粦搴曘€傚崟涓笁瑙掑舰鐨?draw
             * 涓€寰嬩繚鐣欙紝浜ょ粰褰㈢姸灞傚帇鎴愪竴涓き鍦嗚壊鍧楋紱鑳屾櫙鏉垮涓?quad锛? 绱㈠紩锛夈€?*/
            bool single_tri = indices.size() == 3;
            if((cover > 0.55f || wide_band) && !single_tri)
            {
                /* 鑳屾櫙鏉夸笉鐢绘垚澶氳竟褰紙浼氭鎴愮洊浣忓ぉ绌虹殑鐏板潡锛夛紱搴曡壊鐢?glClear 闃舵
                 * 鐢?clear color 娲剧敓鐨勭珫鍚戞笎鍙橀摵濂斤紝杩欓噷鍙礋璐ｈ烦杩囥€?*/
                return;
            }
            /* 澶ч潰绉綆楗卞拰骞崇墖锛氭按闈€佸湴鏉裤€佺伆缃╄繖绫?瑕嗙洊涓€澶х墖鍙堟病鏈夎壊鐩?鐨勯潰锛?
             * 骞虫秱鍚庡氨鏄竴鍧楃洊浣忓ぉ绌虹殑鐏伴ゼ銆傝烦杩囷紝浜ょ粰 glClear 鐨勬笎鍙樺簳鑹层€?*/
            if(cover > 0.12f && zdog_skipgray_mode())
            {
                float mx2 = (float) std::max(rgb[0], std::max(rgb[1], rgb[2]));
                float mn2 = (float) std::min(rgb[0], std::min(rgb[1], rgb[2]));
                if(mx2 < 218.0f && (mx2 - mn2) < 44.0f) return;
            }
        }
        /* 鍗￠€氭。鎶婃湰 draw 鐨勪富鑹插綊鎷㈠埌缁熶竴鐨勮壊鐩?楗卞拰搴?鏄庡害姊笂锛堣 zdog_harmonize锛夈€?
         * 鏁翠釜鍦烘櫙鍥犳鍏辩敤涓€濂楁湁闄愮殑骞虫秱鑹诧紝鑰屼笉鏄嚑鍗佺鐩歌繎鐨勮剰鑹蹭簰鐩告墦鏋躲€?*/
        if(zdog_cartoon_mode())
        {
            unsigned char hc[3];
            zdog_harmonize(rgb, hc);
            for(int c = 0; c < 3; ++c) rgb[c] = hc[c];
        }
        /* 璇箟鍩哄厓锛氬厛鍦?draw 绾у埆鍒や竴娆?杩欐槸涓嶆槸涓湁浣撶Н鐨勯暱鏂逛綋"銆?
         * 鍒ゆ嵁鏄《鐐逛笁杞磋法搴︿箣姣?鈥斺€?鐝婄憵/鐭冲ご鎺ヨ繎 1锛堝綋鎴愮悆锛屼粛璧版き鍦嗗潡锛夛紝
         * 娌夎埞杩欑被鎵佸钩闀挎柟浣撳湪 1.6~4 涔嬮棿锛屾寜 6 涓潰鐢诲嚭鏉ヨ疆寤撴墠瀵瑰緱涓婏紝
         * 鑰屼笉鏄儚闄嶇淮閭ｆ牱鏁翠綋琚尋鎴愪竴涓妞渾銆?*/
        if(zdog_prim_mode() && has_mvp && vmin_ok && pos_attr != 0xFFFFFFFFu)
        {
            float d3[3] = {vmax[0] - vmin[0], vmax[1] - vmin[1], vmax[2] - vmin[2]};
            float hi3 = std::max(d3[0], std::max(d3[1], d3[2]));
            float lo3 = std::min(d3[0], std::min(d3[1], d3[2]));
            float sw = maxcx - mincx, sh = maxcy - mincy;
            /* 鏋佹墎鐨勫骞抽潰锛堟按闈€佸湴鏉匡級锛氬畠浠竴鏃﹁鍘嬫垚妞渾灏辨槸涓€鍧楃洊浣忓崐涓ぉ绌虹殑
             * 鐏伴ゼ銆傜洿鎺ヤ笉鐢伙紝浜ょ粰 glClear 闃舵鐨勭珫鍚戞笎鍙樺綋搴曡壊锛屾洿鎺ヨ繎 Zdog銆?*/
            if(lo3 < hi3 * 0.02f && sw > (float) t.width * 0.5f)
            {
                if(std::getenv("ZCAT_DEBUG_PRIM"))
                {
                    static int s_flat = 0;
                    if(s_flat++ < 12)
                        std::fprintf(stderr, "[zcat-prim] skip plane sw=%.0f d=%.2f,%.2f,%.2f\n",
                                     (double) sw, (double) d3[0], (double) d3[1], (double) d3[2]);
                }
                return;
            }
            bool big = sw * sh > (float) t.width * (float) t.height * 0.03f;
            if(std::getenv("ZCAT_DEBUG_PRIM") && big)
            {
                static int s_prim = 0;
                if(s_prim++ < 40)
                    std::fprintf(stderr,
                                 "[zcat-prim] sw=%.0f sh=%.0f d=%.2f,%.2f,%.2f ratio=%.2f rgb=%u,%u,%u\n",
                                 (double) sw, (double) sh, (double) d3[0], (double) d3[1],
                                 (double) d3[2], (double) (hi3 / std::max(1e-6f, lo3)),
                                 rgb[0], rgb[1], rgb[2]);
            }
            if(big && hi3 > 1e-4f && lo3 > hi3 * 0.12f && hi3 / lo3 >= 1.6f && hi3 / lo3 < 4.0f)
            {
                zdog_draw_box(vmin, vmax, mvp, t, rgb);
                return;
            }
        }
        /* 褰㈢姸灞傦細姣忎釜闈炵┖绨囧帇鎴愪竴涓き鍦嗚壊鍧椼€傛暣鍦?3D 浜庢槸鍙墿"鍑犲潡鍦?锛?
         * 棰滆壊鐢ㄦ湰 draw 鐨勫钩鍧囪壊銆佹寜娣卞害寰皟鏄庡害锛岃繙鍏堢敤鐢诲椤哄簭鍐嶄氦缁?z-buffer銆?*/
        if(zdog_blob_mode())
        {
            /* 褰㈢姸灞傦紙Zdog 瑙傛劅鐨?鍦?shape"锛夛細鎸夊睆骞曡繛閫氭€у垎鐗╀綋锛屼竴涓墿浣撳彧鍑轰竴涓渾銆?
             * 涔嬪墠鎸?4脳4 缃戞牸鍒囷紝鐞冧綋琚垏鎴愬崄鍑犲潡銆佺浉閭荤悆鍙堣骞舵垚涓€涓ぇ妞渾 鈥斺€?
             * 杩欓噷鎹㈡垚"鍗犵敤鏍呮牸 + 骞舵煡闆?锛氭尐鍦ㄤ竴璧风殑闈㈢墖灞炰簬鍚屼竴鐗╀綋锛?
             * 鐗╀綋鐨勬姇褰辩偣浜戝啀鎷熷悎鎴愪竴涓甫鎶楅敮榻跨殑妞渾銆?*/
            /* 闃堝€间笉鍐欐鍍忕礌锛氬彇鏈?draw 涓夎褰㈢殑骞冲潎杈归暱锛岀浉閭婚潰鐗囬棿璺濋噺绾у氨鏄畠銆?
             * 鐞冧綋鐨勯潰鐗囧郊姝よ创鍚?鈫?鏁寸悆涓€涓繛閫氬潡锛涗袱涓悆涔嬮棿闅旂潃涓€涓崐寰勶紝
             * 涓嶄細琚苟鎴愪竴涓紱灏忛奔鐨勯潰鐗囧皬锛岄槇鍊间篃璺熺潃灏忥紝楸肩兢涓嶄細绯婃垚涓€鍥€?*/
            bool zc_on = zdog_cartoon_mode() && tris.size() >= 24 &&
                         !std::getenv("ZCAT_ZDOG_NOCACHE");
            uint64_t zc_key = 0;
            std::vector<ZCShape> zc_out;
            if(zc_on)
            {
                uint64_t h = 1469598103934665603ull;
                auto mixf = [&](float f) {
                    uint32_t u = 0;
                    std::memcpy(&u, &f, sizeof(u));
                    h = (h ^ (uint64_t) u) * 1099511628211ull;
                };
                mixf((float) g_ctx.current_program);
                mixf((float) t.width); mixf((float) t.height);
                mixf((float) tris.size());
                mixf((float) rgb[0]); mixf((float) rgb[1]); mixf((float) rgb[2]);
                size_t step = std::max<size_t>(1, tris.size() / 8);
                for(size_t i = 0; i < tris.size(); i += step)
                {
                    mixf(tris[i].p[0].x); mixf(tris[i].p[0].y);
                    mixf(tris[i].p[2].x); mixf(tris[i].p[2].y);
                    mixf(tris[i].cz);
                }
                for(int k = 0; k < 16; ++k) mixf(mvp[k]);
                zc_key = h;
                std::vector<ZCShape> *hit = nullptr;
                if(zdog_cache_get(h, &hit))
                {
                    zdog_cache_replay(t, *hit);
                    if(env_flag_on("ZCAT_DEBUG_CACHE"))
                    {
                        static int s_ch = 0;
                        if(s_ch++ < 40)
                            std::fprintf(stderr, "[zcat-cache] hit prog=%u shapes=%zu\n",
                                         g_ctx.current_program, hit->size());
                    }
                    return;
                }
            }
            double edge_sum = 0.0;
            int    edge_n   = 0;
            float  spanx2   = std::max(1e-3f, maxcx - mincx);
            float  spany2   = std::max(1e-3f, maxcy - mincy);
            for(const ZdogTri &tr : tris)
                for(int k = 0; k < 3; ++k)
                {
                    const ZdogPt &a = tr.p[k];
                    const ZdogPt &b = tr.p[(k + 1) % 3];
                    edge_sum += std::hypot((double) (b.x - a.x), (double) (b.y - a.y));
                    ++edge_n;
                }
            float mean_edge = edge_n ? (float) (edge_sum / (double) edge_n) : 8.0f;
            /* 鍗￠€氭。瑕?涓€榻夸竴榻?鐨勭粏鑺傦細鍚屼竴鏁村潡鐗╀綋锛堢強鐟氭灊銆佸博鐭炽€佽埞鏉匡級蹇呴』鑳借
             * 鎷嗘垚鍑犲潡锛屽惁鍒欐暣鏉＄強鐟氱骞舵垚涓€涓法鏉裤€傛墍浠ヨ仛绫昏窛绂绘瘮鍘熺敓妗ｆ敹寰楁洿绱э紝
             * 璁╂槑鏄剧殑缂濋殭锛堟灊涓庢灊涔嬮棿锛夌湡鐨勬妸绨囧垏寮€銆?*/
            /* 鍗￠€氭。鐨勮仛绫昏窛绂伙細Zdog 鐨勫満闈㈡槸"灏戣€屾暣"鐨勫舰鐘讹紝涓嶆槸涓€鍫嗙鍧椼€?
             * 3.6 姣斿師鐢熸。绱э紝浣嗘瘮涔嬪墠鐨?2.6 鏉?鈥斺€?鍚屼竴涓墿浣撲笉鍐嶈鍒囨垚涓€鍦扮鐗囷紝
             * 鐩搁偦鐨勫悓绫荤墿浠朵篃鍙湪鐪熸湁澶х紳鐨勫湴鏂规墠鍒嗗紑銆?*/
            float k_link = zdog_cartoon_mode() ? 3.6f : 6.0f;
            if(const char *lk = std::getenv("ZCAT_ZDOG_LINK"))
            {
                float v = (float) std::atof(lk);
                if(v > 0.5f && v < 40.0f) k_link = v;
            }
            float link = std::max(3.0f, mean_edge * k_link);
            link = std::min(link, 0.35f * std::min(spanx2, spany2));
            int gw = std::max(1, std::min(128, (int) std::ceil(spanx2 / link)));
            int gh = std::max(1, std::min(128, (int) std::ceil(spany2 / link)));
            int ns = gw * gh;
            std::vector<int> par(tris.size(), -1);
            for(size_t i = 0; i < tris.size(); ++i) par[i] = (int) i;
            std::vector<std::vector<int>> cellgrid(ns);
            for(size_t i = 0; i < tris.size(); ++i)
            {
                int gx = (int) ((tris[i].cx - mincx) / spanx2 * (float) (gw - 1));
                int gy = (int) ((tris[i].cy - mincy) / spany2 * (float) (gh - 1));
                gx = std::max(0, std::min(gw - 1, gx));
                gy = std::max(0, std::min(gh - 1, gy));
                cellgrid[gy * gw + gx].push_back((int) i);
            }
            auto find_root = [&](int a) { while(par[a] != a) { par[a] = par[par[a]]; a = par[a]; } return a; };
            auto link_thresh = link;
            for(int y = 0; y < gh; ++y)
                for(int x = 0; x < gw; ++x)
                {
                    const std::vector<int> &cur = cellgrid[y * gw + x];
                    if(cur.empty()) continue;
                    for(int dy = 0; dy <= 1; ++dy)
                        for(int dx = -1; dx <= 1; ++dx)
                        {
                            if(dx == 0 && dy == 0) continue;
                            int nx4 = x + dx, ny4 = y + dy;
                            if(nx4 < 0 || nx4 >= gw || ny4 >= gh) continue;
                            const std::vector<int> &oth = cellgrid[ny4 * gw + nx4];
                            for(int a : cur)
                                for(int b : oth)
                                {
                                    float ddx = tris[a].cx - tris[b].cx, ddy = tris[a].cy - tris[b].cy;
                                    if(ddx * ddx + ddy * ddy > link_thresh * link_thresh) continue;
                                    int ra = find_root(a), rb = find_root(b);
                                    if(ra != rb) par[ra] = rb;
                                }
                        }
                }
            struct BlobItem { std::vector<int> idx; float dep; };
            std::vector<BlobItem> items;
            {
                std::vector<int> slot(tris.size(), -1);
                std::vector<BlobItem> tmp;
                for(size_t i = 0; i < tris.size(); ++i)
                {
                    int r = find_root((int) i);
                    if(slot[r] < 0)
                    {
                        slot[r] = (int) tmp.size();
                        BlobItem it; it.dep = 0.0f;
                        tmp.push_back(std::move(it));
                    }
                    BlobItem &it = tmp[slot[r]];
                    it.idx.push_back((int) i);
                    it.dep += tris[i].cz;
                }
                for(BlobItem &it : tmp)
                {
                    /* 鍗曚笁瑙掑舰鐨勭皣涔熻鐣欑潃锛氱粏妗呮潌銆佹捣钘诲皷銆佸悎椤佃繖绫诲父琚垏鎴愬绔嬩竴鐗囷紝
                     * 浠ュ墠鐩存帴 continue 灏辩瓑浜庢妸瀹冧滑浠庣敾闈笂鍒犱簡銆?*/
                    it.dep /= (float) std::max<size_t>(1, it.idx.size());
                    items.push_back(std::move(it));
                }
            }
            /* 鍗￠€氭。锛氬垎绨囨崲鎴?鐗╀綋绌洪棿鍒嗘 + 閮ㄤ欢鍚堝苟"銆?
             * 涓€娈垫槸 mesh 閲岃繛閫氱殑涓€鐗囷紱鍚屼竴鐗╀綋鐨勫悇鐗囷紙楸艰韩/槌?鐪笺€佽埞澹?妗呮潌锛?
             * 鍦ㄧ墿浣撶┖闂撮噷褰兼璐寸潃锛屾寜 AABB 閭昏繎鍐嶅苟涓€娆★紝灏卞洖鍒?涓€涓墿浣撲竴涓舰鐘?銆?
             * 鍏ㄧ▼鍙湅鐗╀綋绌洪棿锛岃窡闀滃ご鏃犲叧锛氬潡杈圭晫涓嶄細涓€甯т竴鍙樸€?*/
            if(zdog_cartoon_mode() && !std::getenv("ZCAT_ZDOG_NOSEG") &&
               !tri_src.empty() && tri_src.size() == tris.size())
            {
                auto t_seg = std::chrono::steady_clock::now();
                std::vector<int> seglab(tris.size(), 0);
                std::vector<int> segcomp;
                zdog_seg_index(indices, ntris, segcomp);
                double ta = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - t_seg).count();
                for(size_t i = 0; i < tris.size(); ++i)
                {
                    int src = tri_src[i];
                    seglab[i] = (src >= 0 && src < ntris) ? segcomp[(size_t) src] : (int) i;
                }
                std::vector<int> srt(seglab.begin(), seglab.end());
                std::sort(srt.begin(), srt.end());
                size_t uniq = (size_t) (std::unique(srt.begin(), srt.end()) - srt.begin());
                if(uniq * 2 > tris.size())
                {
                    /* 娌℃湁鍏变韩绱㈠紩锛堟瘡涓笁瑙掕嚜甯︿笁涓《鐐癸級锛氶€€浣嶇疆鐒婃帴銆?*/
                    zdog_seg_objects(tris, seglab);
                    std::vector<int> s2(seglab.begin(), seglab.end());
                    std::sort(s2.begin(), s2.end());
                    uniq = (size_t) (std::unique(s2.begin(), s2.end()) - s2.begin());
                }
                double tb = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - t_seg).count();
                if(uniq * 2 <= tris.size())
                {
                    /* 閮ㄤ欢琛細缁欐瘡娈电畻鐗╀綋绌洪棿鍖呭洿鐩掞紝鐒跺悗鎶婁簰鐩歌创鐫€锛堥棿闅欏皬浜?
                     * 鏈?draw 瀵硅绾跨殑 4%锛夌殑娈靛苟鎴愪竴涓墿浣撱€?*/
                    size_t cap = std::max<size_t>((size_t) std::max(0, ntris), tris.size());
                    std::vector<int> pid(cap, -1);
                    std::vector<float> pmin(0), pmax(0);
                    for(size_t i = 0; i < tris.size(); ++i)
                    {
                        int c = seglab[i];
                        if(c < 0 || (size_t) c >= cap) continue;
                        int p = pid[(size_t) c];
                        if(p < 0)
                        {
                            p = (int) (pmin.size() / 3);
                            pid[(size_t) c] = p;
                            pmin.resize((size_t) (p + 1) * 3, 1e30f);
                            pmax.resize((size_t) (p + 1) * 3, -1e30f);
                        }
                        for(int k = 0; k < 3; ++k)
                            for(int c2 = 0; c2 < 3; ++c2)
                            {
                                float v = (c2 == 0 ? tris[i].o[k].x : (c2 == 1 ? tris[i].o[k].y : tris[i].o[k].z));
                                float &lo = pmin[(size_t) p * 3 + (size_t) c2];
                                float &hi = pmax[(size_t) p * 3 + (size_t) c2];
                                lo = std::min(lo, v); hi = std::max(hi, v);
                            }
                    }
                    int np = (int) (pmin.size() / 3);
                    if(np > 0)
                    {
                        float dx = pmin[0], dX = pmax[0];
                        for(int p = 0; p < np; ++p)
                            for(int c2 = 0; c2 < 3; ++c2)
                            { dx = std::min(dx, pmin[(size_t) p * 3 + (size_t) c2]);
                              dX = std::max(dX, pmax[(size_t) p * 3 + (size_t) c2]); }
                        float diag = std::max(1e-4f, dX - dx);
                        float gap = diag * 0.04f;
                        std::vector<int> pp((size_t) np);
                        for(int p = 0; p < np; ++p) pp[(size_t) p] = p;
                        auto rootp = [&](int a) {
                            while(pp[(size_t) a] != a) { pp[(size_t) a] = pp[(size_t) pp[(size_t) a]]; a = pp[(size_t) a]; }
                            return a;
                        };
                        for(int a = 0; a < np; ++a)
                            for(int b = a + 1; b < np; ++b)
                            {
                                float sep = 0.0f;
                                for(int c2 = 0; c2 < 3; ++c2)
                                {
                                    float alo = pmin[(size_t) a * 3 + (size_t) c2], ahi = pmax[(size_t) a * 3 + (size_t) c2];
                                    float blo = pmin[(size_t) b * 3 + (size_t) c2], bhi = pmax[(size_t) b * 3 + (size_t) c2];
                                    float d2 = std::max(0.0f, std::max(blo - ahi, alo - bhi));
                                    sep = std::max(sep, d2);
                                }
                                if(sep > gap) continue;
                                int ra = rootp(a), rb = rootp(b);
                                if(ra != rb) pp[(size_t) ra] = rb;
                            }
                        for(int i = 0; i < (int) tris.size(); ++i)
                        {
                            int p = pid[(size_t) seglab[(size_t) i]];
                            seglab[(size_t) i] = (p >= 0) ? rootp(p) : (int) i;
                        }
                    }
                    std::vector<int> slot2(cap, -1);
                    std::vector<BlobItem> tmp2;
                    for(size_t i = 0; i < tris.size(); ++i)
                    {
                        int r = seglab[i];
                        if(r < 0 || (size_t) r >= cap) r = (int) i;
                        if(slot2[(size_t) r] < 0)
                        {
                            slot2[(size_t) r] = (int) tmp2.size();
                            BlobItem it; it.dep = 0.0f;
                            tmp2.push_back(std::move(it));
                        }
                        BlobItem &it2 = tmp2[(size_t) slot2[(size_t) r]];
                        it2.idx.push_back((int) i);
                        it2.dep += tris[i].cz;
                    }
                    for(BlobItem &it2 : tmp2)
                        it2.dep /= (float) std::max<size_t>(1, it2.idx.size());
                    if(tmp2.size() * 2 <= tris.size() + 2)
                        items.swap(tmp2);
                }
                {
                    double ms = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - t_seg).count();
                    g_zc_seg_ms += ms;
                    g_seg_a += ta;
                    g_seg_b += tb - ta;
                    g_seg_c += ms - tb;
                    if(env_flag_on("ZCAT_DEBUG_SEG") && ms > 1.5)
                        std::fprintf(stderr, "[zcat-segslow] prog=%u tris=%zu ntris=%d %.2fms\n",
                                     g_ctx.current_program, tris.size(), ntris, ms);
                }
                if(env_flag_on("ZCAT_DEBUG_SEG"))
                {
                    static int s_seg = 0;
                    if(s_seg++ < 40)
                        std::fprintf(stderr, "[zcat-seg] prog=%u tris=%zu ntris=%d parts=%zu\n",
                                     g_ctx.current_program, tris.size(), ntris, items.size());
                }
            }
            if(std::getenv("ZCAT_DEBUG_ROUND"))
            {
                static int s_round2 = 0;
                if(s_round2++ < 40)
                    std::fprintf(stderr, "[zcat-blob] prog=%u tris=%zu edge=%.1f blobs=%zu\n",
                                 g_ctx.current_program, tris.size(), mean_edge, items.size());
            }
            /* 杩滅殑鍏堢敾锛涙瘡涓墿浣撲竴涓渾锛屾槑搴︽寜鑷韩娣卞害寰皟銆?*/
            auto t_item = std::chrono::steady_clock::now();
            g_zc_item_n += (long long) items.size();
            std::sort(items.begin(), items.end(),
                      [](const BlobItem &a, const BlobItem &b) { return b.dep < a.dep; });
            float zlo = 1e9f, zhi = -1e9f;
            for(const BlobItem &it : items) { zlo = std::min(zlo, it.dep); zhi = std::max(zhi, it.dep); }
            for(const BlobItem &it : items)
            {
                float rel = 0.5f;
                if(zhi > zlo) rel = (it.dep - zlo) / (zhi - zlo);
                float f2 = 1.02f - 0.26f * rel;
                unsigned char crgb2[3] = {
                    (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[0] * f2)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[1] * f2)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[2] * f2))};
                unsigned short dep = (unsigned short) std::max(0.0f, std::min(65535.0f,
                    (it.dep * 0.5f + 0.5f) * 65535.0f));
                /* 鐢ㄩ暱瀹芥瘮鍒?鍦嗕笉鍦?锛屼笉瑕佺敤瑕嗙洊鐜囷細鐞冮潰鏄鎶芥牱鎴愮█鐤忎笁瑙掑舰鐨勶紝
                 * 瑕嗙洊鐜囧ぉ鐒跺緢浣庯紝鐢ㄥ畠褰撳垽鎹細鎶婄悆涔熷垽鎴愰暱鏉°€?
                 * 鐞?鍦嗕笜鐨勫寘鍥寸洅鎺ヨ繎姝ｆ柟锛涜埞浣撱€佹捣钘汇€佹鏉嗐€佺綉鏍肩嚎鏄暱鐨?鈥斺€?
                 * 闀跨殑绨囨嬁涓€涓き鍦嗗幓浠ｏ紝鏁存潯鑸瑰氨绯婃垚涓€鏍归潰鏉★紝杩欑被涓€寰嬪洖閫愪笁瑙掑舰銆?*/
                float bminx = 1e9f, bmaxx = -1e9f, bminy = 1e9f, bmaxy = -1e9f;
                for(int ti2 : it.idx)
                {
                    const ZdogTri &tr2 = tris[(size_t) ti2];
                    for(int k = 0; k < 3; ++k)
                    {
                        bminx = std::min(bminx, tr2.p[k].x); bmaxx = std::max(bmaxx, tr2.p[k].x);
                        bminy = std::min(bminy, tr2.p[k].y); bmaxy = std::max(bmaxy, tr2.p[k].y);
                    }
                }
                float cw = std::max(1.0f, bmaxx - bminx);
                float ch = std::max(1.0f, bmaxy - bminy);
                bool cartoon = zdog_cartoon_mode();
                if(cartoon)
                {
                    float carea = cw * ch;
                    float canv = (float) t.width * (float) t.height;
                    /* 鑳屾櫙鏉裤€佹暣灞忔按闈€佹笎鍙樺箷甯冿細鍗￠€氭。涓嶈杩欎簺锛岀敾闈㈠簳浜ょ粰 glClear 鐨勭函鑹层€?*/
                    if(carea > 0.75f * canv) continue;
                    /* 姘旀场銆佸厜鐐广€佹按鑺便€侀绲細姣忓抚涓€闂€岃繃鐨勭粏灏忓姩鐢伙紝鍗￠€氭。鐩存帴涓嶇敾銆?*/
                    if(carea < 55.0f && it.idx.size() < 6) continue;
                }
                bool blob_ok = std::min(cw, ch) >= 0.62f * std::max(cw, ch) &&
                               std::min(cw, ch) >= 7.0f;
                if(std::getenv("ZCAT_ZDOG_ALLCLUSTER")) blob_ok = true;
                std::vector<ZdogPt> pts;
                pts.reserve(it.idx.size() * 3);
                for(int ti2 : it.idx)
                {
                    const ZdogTri &tr2 = tris[(size_t) ti2];
                    for(int k = 0; k < 3; ++k) pts.push_back(tr2.p[k]);
                }
                if(cartoon)
                {
                    /* 浜ょ粰"鎸夊舰鐘舵棌鐢?鐨勭粺涓€鍏ュ彛锛氳繃澶х殑绨囧厛鍒囧皬锛屽啀閫愬潡鍒ゅ舰
                     * 锛堟柟浣撲笁闈?/ 鍦嗘煴绔洊 / 鍦嗛敟 / 鍦嗭級锛岀粏鑺傛寜鍧椾繚浣忋€?*/
                    static int s_clv = -1;
                    if(s_clv < 0)
                    {
                        const char *e = std::getenv("ZCAT_ZDOG_SPLIT");
                        /* 涓夊眰锛堟渶澶?8 鍧楋級锛氬啀鍒囦笅鍘诲皬鍧楀郊姝や笉鐣欑紳銆佸悇鑷嚫鍖咃紝
                         * blob 閭ｇ杩炴垚涓€鐗囩殑鐢熺墿浼氳鎾曟垚纰庡潡锛屽弽鑰屾洿涓嶅儚褰€?*/
                        s_clv = e ? std::atoi(e) : 3;
                        if(s_clv < 0 || s_clv > 6) s_clv = 3;
                    }
                    /* 鐢荤殑鍚屾椂鎶婃垚鍝佸舰鐘惰涓嬫潵锛氳繖涓?draw 鐨勫嚑浣曟寚绾逛笅涓€甯ц嫢涓嶅彉锛?
                     * 鏁存鑱氱被/鍒囧垎/鍒ゅ舰閮借兘鐪佹帀锛岀洿鎺ラ噸鏀惧凡缁忕儤濂界殑澶氳竟褰€?*/
                    g_zc_out = zc_on ? &zc_out : nullptr;
                    zdog_draw_cartoon_cluster(it.idx, tris, mvp, vx, vy, vw, vh, t, crgb2, s_clv);
                    g_zc_out = nullptr;
                    continue;
                }
                if(blob_ok)
                {
                    zdog_fill_blob(pts, crgb2, t, dep);
                }
                else
                {
                    /* 鍏堟寜鏁寸皣鍑稿寘閾轰竴灞傚簳鑹诧細涓夎褰㈡槸鎸?VSMP 鎶芥牱杩囩殑锛屽彧閫愮墖骞虫秱
                     * 浼氶湶鍑烘娊鏍烽棿闅欙紙鑸瑰３銆佹捣钘荤墖琚挄鎴愮鏉★級銆傞摵搴曞悗鍐嶉€愮墖涓婅壊锛?
                     * 杞粨鏄疄蹇冪殑銆侀潰涓婁粛鏈夐潰鐗囨槑鏆椼€傚崱閫氭。涓婇潰宸茬粡閾鸿繃锛岃烦杩囥€?*/
                    if(!cartoon) zdog_fill_hull(pts, crgb2, t);
                    /* 闀挎潯/澶嶆潅缁撴瀯锛氶€愪笁瑙掑舰骞虫秱 鈥斺€?姣忎釜涓夎褰㈠彇鑷繁鐨?UV 骞冲潎鑹诧紝
                     * 鍐嶆寜娉曠嚎涓庡浐瀹氬厜鍚戝垎妗ｆ槑搴︺€傝埞澹炽€佹捣钘诲彾鐗囥€佺綉鏍肩嚎闈犺繖鏉¤矾淇濅綇銆?*/
                    for(int ti2 : it.idx)
                    {
                        ZdogTri &tr2 = tris[(size_t) ti2];
                        unsigned char c3[3] = {crgb2[0], crgb2[1], crgb2[2]};
                        if(!zdog_flat_mode() && drawtex && tr2.has_uv)
                        {
                            double s[3] = {0, 0, 0};
                            int opaque = 0;
                            for(int k = 0; k < 3; ++k)
                            {
                                unsigned char o[3] = {0, 0, 0};
                                unsigned char a = 0;
                                if(!zdog_texel(*drawtex, tr2.uv[k][0], tr2.uv[k][1], o, a)) continue;
                                if(a >= 16)
                                {
                                    for(int c = 0; c < 3; ++c) s[c] += o[c];
                                    ++opaque;
                                }
                            }
                            if(opaque > 0)
                                for(int c = 0; c < 3; ++c)
                                    c3[c] = (unsigned char) std::min(255.0, s[c] / (double) opaque);
                        }
                        float ax = tr2.p[1].x - tr2.p[0].x, ay = tr2.p[1].y - tr2.p[0].y;
                        float az2 = tr2.p[1].z - tr2.p[0].z;
                        float bx = tr2.p[2].x - tr2.p[0].x, by = tr2.p[2].y - tr2.p[0].y;
                        float bz2 = tr2.p[2].z - tr2.p[0].z;
                        float nx = ay * bz2 - az2 * by;
                        float ny = az2 * bx - ax * bz2;
                        float nz = ax * by - ay * bx;
                        float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                        float shade = 0.80f;
                        if(len > 1e-6f)
                        {
                            float ux = nx / len, uy = ny / len, uz = nz / len;
                            float d = std::fabs(ux * -0.42f + uy * -0.55f + uz * -0.72f);
                            if(cartoon)
                            {
                                /* Zdog 鐨勯潰锛氫笉鏄钩婊戞槑鏆楋紝鑰屾槸鎶婃湞鍚戦噺鍖栨垚涓夋。銆?
                                 * 鍦嗘煴渚ч潰/閿ラ潰/绠变綋鐨勬闈㈠洜姝ゅ悇鑷垚涓€鐗囧钩鑹诧紝
                                 * 鏂瑰舰銆佷笁妫遍敟銆佸渾閿ラ兘鑳戒竴鐪艰鍑烘潵銆?*/
                                shade = d > 0.62f ? 1.04f : (d > 0.33f ? 0.86f : 0.68f);
                            }
                            else
                            {
                                shade = 0.70f + 0.34f * d;
                            }
                        }
                        unsigned char cs[3] = {
                            (unsigned char) std::min(255.0f, (float) c3[0] * shade),
                            (unsigned char) std::min(255.0f, (float) c3[1] * shade),
                            (unsigned char) std::min(255.0f, (float) c3[2] * shade)};
                        std::vector<ZdogPt> f = {tr2.p[0], tr2.p[1], tr2.p[2]};
                        zdog_fill_hull(f, cs, t);
                    }
                }
            }
            g_zc_item_ms += std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - t_item).count();
            if(zc_on && !zc_out.empty()) zdog_cache_put(zc_key, zc_out);
            return;
        }
        if(std::getenv("ZCAT_DEBUG_HULL"))
        {
            static int s_hull_logs2 = 0;
            float dz = 0.0f;
            float dw = 0.0f;
            for(const ZdogTri &tr : tris) { dz += tr.cz; dw += tr.cw; }
            dz /= (float) tris.size();
            dw /= (float) tris.size();
            if(s_hull_logs2++ < 60)
                std::fprintf(stderr, "[zcat-hull] tris=%zu rgb=%u,%u,%u z=%.3f w=%.1f box=%.0f,%.0f-%.0f,%.0f\n",
                             tris.size(), rgb[0], rgb[1], rgb[2], dz, dw,
                             (float) mincx, (float) mincy, (float) maxcx, (float) maxcy);
        }
        /* 閫愪笁瑙掑舰骞虫秱 + 娉曠嚎鏂瑰悜鏄庡害鍒嗘。锛氫綆澶氳竟褰㈤潰鐗囨劅锛岃浆鎶樺拰杞粨鏇村鏄撹鍑烘潵銆?*/
        if(!std::getenv("ZCAT_ZDOG_HULL"))
        {
            /* 绗竴閬嶏細姣忎釜涓夎褰㈡寜鑷繁涓変釜椤剁偣鐨?UV 鍙栧钩鍧囪壊銆?*/
            for(auto &tr : tris)
            {
                tr.live = true;
                tr.tc[0] = rgb[0]; tr.tc[1] = rgb[1]; tr.tc[2] = rgb[2];
                if(!zdog_flat_mode() && drawtex && tr.has_uv)
                {
                    double s[3] = {0, 0, 0};
                    int n = 0, opaque = 0;
                    for(int k = 0; k < 3; ++k)
                    {
                        unsigned char o[3] = {0, 0, 0};
                        unsigned char a = 0;
                        if(!zdog_texel(*drawtex, tr.uv[k][0], tr.uv[k][1], o, a)) continue;
                        if(a >= 16)
                        {
                            for(int c = 0; c < 3; ++c) s[c] += (double) o[c];
                            ++opaque;
                        }
                        ++n;
                    }
                    if(n > 0 && opaque == 0) { tr.live = false; continue; }
                    if(opaque > 0)
                    {
                        tr.tc[0] = (unsigned char) std::min(255.0, s[0] / (double) opaque);
                        tr.tc[1] = (unsigned char) std::min(255.0, s[1] / (double) opaque);
                        tr.tc[2] = (unsigned char) std::min(255.0, s[2] / (double) opaque);
                    }
                }
            }
            /* 绗簩閬嶏細鎸夎壊鐩告妸涓夎褰㈠垎鍒版渶澶?4 涓壊鏃忥紝鍚屾棌缁熶竴鐢ㄦ棌鍐呭钩鍧囪壊銆?
             * 杩欐牱涓€涓?draw 閲屾棦鏈夎埞浣撶殑缁裤€佺敳鏉跨殑妫曪紝涔熶笉浼氬洜璐村浘鍣偣璺宠壊璺冲緱婊¤劯鑺便€?*/
            struct ZdogHueBin { double s[3]; int n; };
            ZdogHueBin bins[4] = {{{0,0,0},0},{{0,0,0},0},{{0,0,0},0},{{0,0,0},0}};
            std::vector<int> tri_bin(tris.size(), -1);
            int total = 0;
            for(size_t ti = 0; ti < tris.size(); ++ti)
            {
                ZdogTri &tr = tris[ti];
                if(!tr.live) continue;
                float r = (float) tr.tc[0], g = (float) tr.tc[1], b = (float) tr.tc[2];
                float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
                float hue = 0.0f;
                if(mx - mn > 1.0f)
                {
                    if(mx == r) hue = 60.0f * std::fmod((g - b) / (mx - mn) + 6.0f, 6.0f);
                    else if(mx == g) hue = 60.0f * ((b - r) / (mx - mn) + 2.0f);
                    else hue = 60.0f * ((r - g) / (mx - mn) + 4.0f);
                }
                int bi = zdog_flat_mode() ? 0 : ((int) (hue / 90.0f) % 4);
                tri_bin[ti] = bi;
                bins[bi].s[0] += tr.tc[0]; bins[bi].s[1] += tr.tc[1]; bins[bi].s[2] += tr.tc[2];
                ++bins[bi].n;
                ++total;
            }
            (void) total;
            for(int i = 0; i < 4; ++i)
                if(bins[i].n > 0)
                    for(int c = 0; c < 3; ++c) bins[i].s[c] /= (double) bins[i].n;
            for(auto &tr : tris)
            {
                if(!tr.live) continue;
                if(tri_bin[&tr - &tris[0]] >= 0)
                {
                    int bi = tri_bin[&tr - &tris[0]];
                    if(bins[bi].n > 0)
                        for(int c = 0; c < 3; ++c)
                            tr.tc[c] = (unsigned char) std::min(255.0, bins[bi].s[c]);
                }
                float ax = tr.p[1].x - tr.p[0].x, ay = tr.p[1].y - tr.p[0].y, az2 = tr.p[1].z - tr.p[0].z;
                float bx = tr.p[2].x - tr.p[0].x, by = tr.p[2].y - tr.p[0].y, bz2 = tr.p[2].z - tr.p[0].z;
                float nx = ay * bz2 - az2 * by;
                float ny = az2 * bx - ax * bz2;
                float nz = ax * by - ay * bx;
                /* 鍗曚笁瑙掑舰灏卞悶鎺夊洓鍒嗕箣涓€灞忥紝鍑犱箮涓€瀹氭槸鑳屾櫙鏉挎垨鎶曞奖鍧忔帀鐨勫法澶ч潰鐗囷紝
                 * 骞虫秱鍚庡彧浼氬彉鎴愮洊浣忓満鏅殑鑹插潡锛岃烦杩囥€傛甯镐綆妯＄墿浣撶殑闈㈣繙灏忎簬杩欎釜閲忕骇銆?*/
                float e1x = tr.p[1].x - tr.p[0].x, e1y = tr.p[1].y - tr.p[0].y;
                float e2x = tr.p[2].x - tr.p[0].x, e2y = tr.p[2].y - tr.p[0].y;
                float tri_area = std::fabs(e1x * e2y - e1y * e2x) * 0.5f;
                if(tri_area > (float) t.width * (float) t.height * 0.20f) continue;
                float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                float shade = 0.80f;
                if(len > 1e-6f)
                {
                    float ux = nx / len, uy = ny / len, uz = nz / len;
                    float d = std::fabs(ux * -0.42f + uy * -0.55f + uz * -0.72f);
                    shade = 0.70f + 0.34f * d;
                }
                unsigned char crgb[3] = {
                    (unsigned char) std::max(0.0f, std::min(255.0f, (float) tr.tc[0] * shade)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, (float) tr.tc[1] * shade)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, (float) tr.tc[2] * shade))};
                std::vector<ZdogPt> f = {tr.p[0], tr.p[1], tr.p[2]};
                zdog_fill_hull(f, crgb, t);
            }
            return;
        }
        int order[64];
        float az[64];
        for(int b = 0; b < nb; ++b)
        {
            order[b] = b;
            az[b] = bn[b] ? bz[b] / (float) bn[b] : -2.0f;
        }
        float zmin = 1e9f, zmax = -1e9f;
        for(int b = 0; b < nb; ++b)
            if(bn[b]) { zmin = std::min(zmin, az[b]); zmax = std::max(zmax, az[b]); }
        /* 杩滅殑鍏堢敾锛岃繎鐨勫悗鐢伙紝鍑忓皯瑕嗙洊閲嶇敾銆?*/
        for(int i = 0; i < nb; ++i)
            for(int j = i + 1; j < nb; ++j)
                if(az[order[j]] < az[order[i]]) std::swap(order[i], order[j]);
        for(int oi = 0; oi < nb; ++oi)
        {
            int b = order[oi];
            if(bucket[b].size() < 3) continue;
            /* 姣忎釜闈㈢皣鎸夎嚜韬繁搴﹀井璋冩槑搴︼紝鏃繚鎸佸崟鑹插钩娑傦紝鍙堣兘璇诲嚭鐗╀綋鐨勪綋绉拰灞傛銆?*/
            float f = 1.0f;
            if(zmax > zmin)
            {
                float rel = (az[b] - zmin) / (zmax - zmin);
                f = 1.02f - 0.26f * rel;
            }
            unsigned char crgb[3] = {
                (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[0] * f)),
                (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[1] * f)),
                (unsigned char) std::max(0.0f, std::min(255.0f, (float) rgb[2] * f))};
            zdog_fill_hull(bucket[b], crgb, t);
        }
        if(std::getenv("ZCAT_DEBUG_HULL"))
        {
            static int s_hull_logs = 0;
            if(s_hull_logs++ < 40)
                std::fprintf(stderr, "[zcat-hull] prog=%u tris=%zu grid=%d rgb=%u,%u,%u box=%.0f,%.0f-%.0f,%.0f\n",
                             g_ctx.current_program, tris.size(), grid,
                             rgb[0], rgb[1], rgb[2],
                             (float) mincx, (float) mincy, (float) maxcx, (float) maxcy);
        }
        return;
    }
    /* Zdog 涓嬫病鏈変綅缃睘鎬х殑 3D draw 鏃犳硶鍘嬫垚鑹插潡锛岀洿鎺ヨ烦杩囷紝閬垮厤閫€鍥為€愪笁瑙掑舰鍏夋爡銆?*/
    if(zdog_mode() && has_mvp) return;
    /* 鍏ㄥ睆鍚庡鐞?姘撮潰甯哥敤鍗曚釜鏃?MVP 涓夎褰㈤摵灞忥紱Zdog 涓嬭烦杩囷紝閬垮厤涓€鍧楃伆涓夎鐩栦綇澶╃┖銆?*/
    if(zdog_mode() && !has_mvp && indices.size() == 3)
    {
        /* 鏃?MVP 鐨勫崟涓夎褰細澶氭暟鏄叏灞忓悗澶勭悊/姘撮潰锛岃烦杩囷紱浣嗛〉闈富浣撲篃鍙兘鏄?
         * 杩欐牱涓€涓笁瑙掑舰锛坔ello-webgl 灏辨槸锛夈€傛湁椤剁偣鑹茬殑鏀捐锛屽惁鍒欒烦杩囥€?*/
        unsigned char vc3[3] = {0, 0, 0};
        if(!zdog_vertex_color(*p, indices, vc3)) return;
    }
    if(std::getenv("ZCAT_DEBUG_MVP"))
    {
        static int s_mvp_logs = 0;
        if(s_mvp_logs++ < 6)
        {
            std::fprintf(stderr, "[zcat-mvp] prog=%u has=%d\n", g_ctx.current_program, has_mvp ? 1 : 0);
            std::fprintf(stderr, "[zcat-mvp]  %9.4f %9.4f %9.4f %9.4f\n", mvp[0], mvp[1], mvp[2], mvp[3]);
            std::fprintf(stderr, "[zcat-mvp]  %9.4f %9.4f %9.4f %9.4f\n", mvp[4], mvp[5], mvp[6], mvp[7]);
            std::fprintf(stderr, "[zcat-mvp]  %9.4f %9.4f %9.4f %9.4f\n", mvp[8], mvp[9], mvp[10], mvp[11]);
            std::fprintf(stderr, "[zcat-mvp]  %9.4f %9.4f %9.4f %9.4f\n", mvp[12], mvp[13], mvp[14], mvp[15]);
        }
    }
    /* 2D 鐫€鑹插櫒锛坔alo / sprites锛夌敤 mat2 view_transform 鎶婂儚绱犲潗鏍囧彉鍒拌鍓┖闂达紝
     * 娌℃湁 mat4銆備箣鍓嶅彧璁?mat4锛屽鑷磋繖浜涢〉闈㈤《鐐圭暀鍦ㄥ儚绱犵┖闂淬€佸叏閮ㄨ瑁佹帀銆?*/
    const float *view2 = find_mat2(*p, {"view_transform", "u_view_transform", "viewMatrix", "u_viewMatrix"});

    /* 2D 绮剧伒锛氶《鐐规槸涓績鐐癸紝闈?cornerOffset/spriteSize/rotation 灞曞紑鍥涜銆?
     * CPU 绔病鏈夎窇椤剁偣鐫€鑹插櫒锛岃繖閲屾寜灞炴€у悕琛ュ悓鏍风殑灞曞紑銆?*/
    GLuint corner_attr = 0xFFFFFFFFu, sprite_size_attr = 0xFFFFFFFFu, rotation_attr = 0xFFFFFFFFu;
    GLuint sprite_frame_attr = 0xFFFFFFFFu, sprite_texsize_attr = 0xFFFFFFFFu;
    GLuint sprite_perrow_attr = 0xFFFFFFFFu, sprite_frames_attr = 0xFFFFFFFFu;
    GLuint sprite_weights_attr = 0xFFFFFFFFu;
    for(const ZActiveAttrib &a : active_attribs(*p))
    {
        if(a.name == "cornerOffset") corner_attr = (GLuint) a.location;
        else if(a.name == "spriteSize") sprite_size_attr = (GLuint) a.location;
        else if(a.name == "rotation") rotation_attr = (GLuint) a.location;
        else if(a.name == "perSpriteFrameOffset") sprite_frame_attr = (GLuint) a.location;
        else if(a.name == "spriteTextureSize") sprite_texsize_attr = (GLuint) a.location;
        else if(a.name == "spritesPerRow") sprite_perrow_attr = (GLuint) a.location;
        else if(a.name == "numFrames") sprite_frames_attr = (GLuint) a.location;
        else if(a.name == "textureWeights") sprite_weights_attr = (GLuint) a.location;
    }
    bool sprite_expand = !has_mvp && !view2 && corner_attr != 0xFFFFFFFFu &&
                         sprite_size_attr != 0xFFFFFFFFu && rotation_attr != 0xFFFFFFFFu;
    bool sprite_atlas = sprite_expand && sprite_frame_attr != 0xFFFFFFFFu &&
                        sprite_texsize_attr != 0xFFFFFFFFu &&
                        sprite_perrow_attr != 0xFFFFFFFFu &&
                        sprite_frames_attr != 0xFFFFFFFFu;
    /* Zdog 涓嬫病鏈?3D MVP銆佷篃涓嶆槸 2D 绮剧伒鐨?draw锛堝叏灞忔按闈?鍚庡鐞嗗洓杈瑰舰锛夌洿鎺ヨ烦杩囥€?
     * 渚嬪锛氱粯鍒舵湰韬甫椤剁偣鑹茬殑锛屽線寰€鏄〉闈㈠敮涓€涓讳綋锛堝 hello-webgl 鐨勪笁瑙掑舰锛夛紝鏀捐銆?*/
    if(zdog_mode() && !has_mvp && !view2 && !sprite_expand)
    {
        unsigned char vc4[3] = {0, 0, 0};
        if(!zdog_vertex_color(*p, indices, vc4)) return;
    }
    float sprite_time_offset = uniform_scalar(*p, "u_frameOffset", 0.0f);

    /* GL_LINES / GL_LINE_STRIP / GL_LINE_LOOP锛歓Cat 鍙細鐢讳笁瑙掑舰锛岃繖浜涚嚎妯″紡
     * 浠ュ墠琚綋鎴愪笁瑙掑舰鐩存帴濉炶繘鍏夋爡锛岀嚎妗嗛〉闈紙grid-tower 涔嬬被锛夊嚭鏉ョ殑鏄竴鍥㈠洟
     * 涔辫繛鐨勫杈瑰舰銆傝繖閲屾妸姣忔潯绾挎鎵╂垚 2px 瀹界殑鍥涜竟褰紝鍐嶈蛋鍚屼竴鏉＄汗鐞嗗厜鏍呰矾寰勩€?*/
    if(mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP)
    {
        if(!attrib_enabled(pos_attr)) return;
        int lvx = t.viewport[0], lvy = t.viewport[1];
        int lvw = t.viewport[2], lvh = t.viewport[3];
        if(lvw <= 0) { lvw = t.width; lvx = 0; }
        if(lvh <= 0) { lvh = t.height; lvy = 0; }
        if(lvw <= 0 || lvh <= 0) return;
        static ZTexture s_line_white;
        const ZTexture *line_tex = (use_texture && tit != g_ctx.textures.end()) ? &tit->second : nullptr;
        if(!line_tex)
        {
            /* 娌℃湁璐村浘锛堟垨娌＄粦瀹氭垚鍔燂級鏃剁敤 1x1 鐧借创鍥撅紝鐪熸棰滆壊闈犱笅闈㈢殑 tint
             * 浼犺繘鍘伙紱鐧借创鍥鹃噰鏍锋亽涓?255锛屼笉浼氳 UV 鏂瑰悜甯﹀亸銆?*/
            if(s_line_white.data.empty())
            {
                s_line_white.width = s_line_white.height = 1;
                s_line_white.data.assign(4, 255);
                s_line_white.min_filter = s_line_white.mag_filter = GL_NEAREST;
            }
            line_tex = &s_line_white;
        }
        /* 鏁翠綋鏌撹壊锛氶《鐐硅壊 > uniform 棰滆壊 > 鐗囧厓鐫€鑹插櫒閲岀殑甯搁噺 vec4 > 绋嬪簭榛樿鑹?*/
        float line_color[4] = {p->color[0], p->color[1], p->color[2], p->color[3]};
        bool line_color_found = false;
        for(const ZUniform &u : p->uniforms)
        {
            if((u.name == "u_color" || u.name == "color") &&
               (u.type == GL_FLOAT_VEC4 || u.type == GL_FLOAT_VEC3))
            {
                line_color[0] = u.f[0];
                line_color[1] = u.f[1];
                line_color[2] = u.f[2];
                line_color[3] = (u.type == GL_FLOAT_VEC4) ? u.f[3] : 1.0f;
                line_color_found = true;
                break;
            }
        }
        if(!line_color_found && frag_const_rgba(*p, line_color)) line_color_found = true;
        size_t segs = 0;
        if(mode == GL_LINES) segs = indices.size() / 2;
        else if(mode == GL_LINE_LOOP) segs = indices.size();
        else segs = indices.size() > 1 ? indices.size() - 1 : 0;
        for(size_t s = 0; s < segs; ++s)
        {
            size_t ia, ib;
            if(mode == GL_LINES) { ia = indices[s * 2]; ib = indices[s * 2 + 1]; }
            else if(mode == GL_LINE_LOOP) { ia = indices[s]; ib = indices[(s + 1) % indices.size()]; }
            else { ia = indices[s]; ib = indices[s + 1]; }
            float av[4], bv[4];
            read_attrib(pos_attr, (int) ia, av);
            read_attrib(pos_attr, (int) ib, bv);
            float ca4[4], cb4[4];
            ca4[0] = mvp[0] * av[0] + mvp[4] * av[1] + mvp[8] * av[2] + mvp[12];
            ca4[1] = mvp[1] * av[0] + mvp[5] * av[1] + mvp[9] * av[2] + mvp[13];
            ca4[2] = mvp[2] * av[0] + mvp[6] * av[1] + mvp[10] * av[2] + mvp[14];
            ca4[3] = mvp[3] * av[0] + mvp[7] * av[1] + mvp[11] * av[2] + mvp[15];
            cb4[0] = mvp[0] * bv[0] + mvp[4] * bv[1] + mvp[8] * bv[2] + mvp[12];
            cb4[1] = mvp[1] * bv[0] + mvp[5] * bv[1] + mvp[9] * bv[2] + mvp[13];
            cb4[2] = mvp[2] * bv[0] + mvp[6] * bv[1] + mvp[10] * bv[2] + mvp[14];
            cb4[3] = mvp[3] * bv[0] + mvp[7] * bv[1] + mvp[11] * bv[2] + mvp[15];
            if(ca4[3] < 1e-5f || cb4[3] < 1e-5f) continue;
            float anx = ca4[0] / ca4[3], any = ca4[1] / ca4[3];
            float bnx = cb4[0] / cb4[3], bny = cb4[1] / cb4[3];
            /* 鐩存帴钀藉埌灞忓箷鍍忕礌鍧愭爣锛堜笌 draw_textured 瀹屽叏鍚屼竴濂楁崲绠楋紝鍚?viewport 鍋忕Щ涓?y 缈昏浆锛?*/
            float sax = (float) lvx + (anx * 0.5f + 0.5f) * (float) lvw;
            float say = (float) t.height - ((float) lvy + (any * 0.5f + 0.5f) * (float) lvh);
            float sbx = (float) lvx + (bnx * 0.5f + 0.5f) * (float) lvw;
            float sby = (float) t.height - ((float) lvy + (bny * 0.5f + 0.5f) * (float) lvh);
            float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 0.0f};
            if(attrib_enabled(uv_attr))
            {
                float ta[4], tb[4];
                read_attrib(uv_attr, (int) ia, ta);
                read_attrib(uv_attr, (int) ib, tb);
                uv0[0] = ta[0]; uv0[1] = ta[1];
                uv1[0] = tb[0]; uv1[1] = tb[1];
            }
            float tca[3] = {line_color[0], line_color[1], line_color[2]};
            float tcb[3] = {line_color[0], line_color[1], line_color[2]};
            if(attrib_enabled(color_attr))
            {
                float ta[4], tb[4];
                read_attrib(color_attr, (int) ia, ta);
                read_attrib(color_attr, (int) ib, tb);
                tca[0] = ta[0]; tca[1] = ta[1]; tca[2] = ta[2];
                tcb[0] = tb[0]; tcb[1] = tb[1]; tcb[2] = tb[2];
            }
            draw_line_band(*p, line_tex, gain, sax, say, sbx, sby,
                           ca4[2] / ca4[3], cb4[2] / cb4[3], uv0, uv1, tca, tcb, t);
        }
        return;
    }

    /* 椤剁偣鐫€鑹插櫒閲岀洿鎺ョ畻 varying 棰滆壊锛坱dl 鐨?u_color/u_color2锛夋椂锛孋PU 鍏夋爡鎷夸笉鍒?
     * 椤剁偣鑹插睘鎬э紱姝ゆ椂鐢?uniform u_color 褰撴暣鐗囬鑹诧紝鍚﹀垯 p->color 鐨勯粯璁ゅ€间細璁?
     * 涓夎褰⑩€滅敾浜嗕絾涓嶅彲瑙佲€濓紙electricflower 鐨勬暣灞?clear 鑹诧級銆?*/
    float fallback_color[4] = {p->color[0], p->color[1], p->color[2], p->color[3]};
    if(!attrib_enabled(color_attr) && !use_texture && !lit)
    {
        for(const ZUniform &u : p->uniforms)
        {
            if((u.name == "u_color" || u.name == "color") &&
               (u.type == GL_FLOAT_VEC4 || u.type == GL_FLOAT_VEC3))
            {
                fallback_color[0] = u.f[0];
                fallback_color[1] = u.f[1];
                fallback_color[2] = u.f[2];
                fallback_color[3] = (u.type == GL_FLOAT_VEC4) ? u.f[3] : 1.0f;
                break;
            }
        }
    }

    /* electricflower 鐨勯《鐐圭潃鑹插櫒鐢?texCoord.x 椹卞姩涓夋鏃嬭浆锛屾妸骞抽潰娈垫壄鎴愯姳褰紱
     * CPU 绔彧鍋?MVP锛屽嚑浣曚細閫€鍖栨垚涓€鍥㈠～婊″睆骞曠殑绾㈠潡銆傝繖閲屾寜鍚屼竴鍏紡琛ョ畻鏃嬭浆銆?*/
    bool flower_warp = vertex_source_has(*p, "rotateZ(rotateX(rotateY");
    /* tdl 的全屏 quad：uv 由顶点着色器从 position 算出来，属性缓冲里没有 texCoord。
     * v_texCoord = (position.xy + vec2(1.0, 1.0)) / 2.0 */
    const bool quad_uv_prog = vertex_source_has(*p, "(position.xy + vec2(1.0, 1.0)) / 2.0");
    float flower_time = uniform_scalar(*p, "u_time", 0.0f);
    float flower_c1[4] = {fallback_color[0], fallback_color[1], fallback_color[2], fallback_color[3]};
    float flower_c2[4] = {fallback_color[0], fallback_color[1], fallback_color[2], fallback_color[3]};
    if(flower_warp)
    {
        uniform_vec4(*p, "u_color", flower_c1);
        uniform_vec4(*p, "u_color2", flower_c2);
    }

    /* field 的草地：顶点着色器用 bladeId(vec4) 把 100 份 blade 平面铺开并做广告牌，
     * 只走 MVP 的话 100 份全叠在原点，整屏就一块灰面。这里按原公式在 CPU 端补算。 */
    const bool grass_prog = vertex_source_has(*p, "bladeId");
    GLuint     grass_blade_attr = 0xFFFFFFFFu;
    float      grass_w[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float      grass_vi[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float      grass_time = 0.0f, grass_bw = 0.041f, grass_tw = 0.007f, grass_sp = 0.06f;
    float      grass_hr = 0.1f, grass_sway = 0.09f, grass_xw = 2.45f, grass_zw = 4.95f;
    float      grass_xt = 2.07f, grass_zt = 0.94f, grass_r1m = 0.37f, grass_r2m = 2.89f;
    float      grass_ep1 = 2.37f, grass_ep2 = 1.63f, grass_epx = 8.06f, grass_epz = 5.02f;
    float      grass_er = 0.2f;
    if(grass_prog)
    {
        grass_blade_attr = attrib_exact(*p, "bladeId");
        if(grass_blade_attr == 0xFFFFFFFFu) grass_blade_attr = attrib_for_role(*p, "bladeId", 1);
        if(const float *gm = uniform_matrix(*p, "world")) std::memcpy(grass_w, gm, sizeof grass_w);
        if(const float *gm = uniform_matrix(*p, "viewInverse")) std::memcpy(grass_vi, gm, sizeof grass_vi);
        grass_time = uniform_scalar(*p, "time", 0.0f);
        grass_bw   = uniform_scalar(*p, "bladeWidth", grass_bw);
        grass_tw   = uniform_scalar(*p, "topWidth", grass_tw);
        grass_sp   = uniform_scalar(*p, "bladeSpacing", grass_sp);
        grass_hr   = uniform_scalar(*p, "heightRange", grass_hr);
        grass_sway = uniform_scalar(*p, "swayRange", grass_sway);
        grass_xw   = uniform_scalar(*p, "xWorldMult", grass_xw);
        grass_zw   = uniform_scalar(*p, "zWorldMult", grass_zw);
        grass_xt   = uniform_scalar(*p, "xTimeMult", grass_xt);
        grass_zt   = uniform_scalar(*p, "zTimeMult", grass_zt);
        grass_r1m  = uniform_scalar(*p, "rand1Mult", grass_r1m);
        grass_r2m  = uniform_scalar(*p, "rand2Mult", grass_r2m);
        grass_ep1  = uniform_scalar(*p, "elevationPeriod1", grass_ep1);
        grass_ep2  = uniform_scalar(*p, "elevationPeriod2", grass_ep2);
        grass_epx  = uniform_scalar(*p, "elevationPointX", grass_epx);
        grass_epz  = uniform_scalar(*p, "elevationPointZ", grass_epz);
        grass_er   = uniform_scalar(*p, "elevationRange", grass_er);
    }

    /* blob 鐨?marching_cube_fs 鑷繁绠楀厜鐓э細
     *   ambient = mix(u_ambientDown, u_ambientUp, (n.y+1)/2)
     *   final   = sqrt(ambient + light*u_lightColor + glare)
     * 鍙寜鍥哄畾鍏夌畻鍑烘潵鏄竴鍥㈣繎榛戯紝杩欓噷鎸夊畠鐨?uniform 鍘熸牱姹傚€笺€?*/
    /* grid-tower: vertex shader lifts each cube by mod(columnRowTimeOffset.y + rowOffset,
     * towerHeight) and scales by flag. Without this every cube stays in one flat ring. */
    const bool tower_prog = vertex_source_has(*p, "columnRowTimeOffset") &&
                            vertex_source_has(*p, "towerHeight");
    GLuint tower_cro_attr = 0xFFFFFFFFu, tower_flag_attr = 0xFFFFFFFFu;
    float tower_row_off = 0.0f, tower_h = 1.0f, tower_time = 0.0f;
    if(tower_prog)
    {
        tower_cro_attr = attrib_exact(*p, "columnRowTimeOffset");
        if(tower_cro_attr == 0xFFFFFFFFu) tower_cro_attr = attrib_for_role(*p, "columnRowTimeOffset", 1);
        tower_flag_attr = attrib_exact(*p, "flag");
        if(tower_flag_attr == 0xFFFFFFFFu) tower_flag_attr = attrib_for_role(*p, "flag", 1);
        tower_row_off = uniform_scalar(*p, "rowOffset", 0.0f);
        tower_h       = uniform_scalar(*p, "towerHeight", 1.0f);
        tower_time    = uniform_scalar(*p, "time", 0.0f);
    }

    float blob_amb_up[4] = {0.2f, 0.2f, 0.2f, 1.0f};
    float blob_amb_dn[4] = {0.1f, 0.1f, 0.1f, 1.0f};
    float blob_light_col[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float blob_light_dir[3] = {0.0f, 1.0f, 0.0f};
    bool blob_shade = uniform_vec4(*p, "u_ambientUp", blob_amb_up) &&
                      uniform_vec4(*p, "u_lightColor", blob_light_col);
    const float *blob_world = nullptr, *blob_worldview = nullptr;
    if(blob_shade)
    {
        uniform_vec4(*p, "u_ambientDown", blob_amb_dn);
        uniform_vec3(*p, "u_lightDir", blob_light_dir);
        blob_world = find_mat4(*p, {"u_world", "world"});
        blob_worldview = find_mat4(*p, {"u_worldview", "worldview"});
    }

    /* tdl base / env 鐫€鑹插櫒鐨?uniform 棰勫彇锛坉ynamic-cubemap 绛夐〉锛夈€?*/
    float tdl_light_color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float tdl_light_pos[3] = {0.0f, 0.0f, 0.0f};
    float tdl_spec_color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float tdl_shininess = 50.0f, tdl_spec_factor = 0.2f;
    const float *tdl_world = nullptr, *tdl_wit = nullptr, *tdl_viewinv = nullptr;
    const ZTexture *tdl_env_tex = nullptr;
    if(tdl_lit)
    {
        uniform_vec4(*p, "lightColor", tdl_light_color);
        uniform_vec3(*p, "lightWorldPos", tdl_light_pos);
        uniform_vec4(*p, "specular", tdl_spec_color);
        tdl_shininess = uniform_scalar(*p, "shininess", 50.0f);
        tdl_spec_factor = uniform_scalar(*p, "specularFactor", 0.2f);
        tdl_world = find_mat4(*p, {"world"});
        tdl_wit = find_mat4(*p, {"worldInverseTranspose"});
        tdl_viewinv = find_mat4(*p, {"viewInverse"});
    }
    else if(env_reflect_prog)
    {
        tdl_world = find_mat4(*p, {"world"});
        tdl_wit = find_mat4(*p, {"worldInverseTranspose"});
        tdl_viewinv = find_mat4(*p, {"viewInverse"});
        for(const ZUniform &u : p->uniforms)
        {
            if(u.type != 0x8B60) continue; /* SAMPLER_CUBE */
            int unit = u.i[0];
            if(unit < 0 || unit >= 8) unit = 0;
            auto it = g_ctx.textures.find(g_ctx.bound_cube[unit]);
            if(it != g_ctx.textures.end() && it->second.is_cube && it->second.face_w[0] > 0)
            {
                tdl_env_tex = &it->second;
                break;
            }
        }
        /* 浼樺厛鐢?闈㈡渶澶?鐨勭珛鏂逛綋璐村浘锛氬姩鎬?FBO 绔嬫柟鍥惧線寰€鍙湁 256锛屼笖閮ㄥ垎闈㈣繕鏄?tdl 鐨?
           1脳1 鍗犱綅鍍忕礌锛涜€岄〉闈㈠悓鏃跺姞杞界殑鐪熷疄鐜绔嬫柟鍥撅紙澶╃┖鐩掔収鐗囷紝512锛夋洿瀹屾暣锛?
           闀滃儚鐞冨弽灏勫畠鏇存帴杩戝師椤垫晥鏋溿€?*/
        for(const auto &kv : g_ctx.textures)
        {
            const ZTexture &t = kv.second;
            if(!t.is_cube || t.face_w[0] <= 0) continue;
            if(!tdl_env_tex || t.face_w[0] > tdl_env_tex->face_w[0]) tdl_env_tex = &t;
        }
        if(!tdl_env_tex)
        {
            for(const auto &kv : g_ctx.textures)
                if(kv.second.is_cube && kv.second.face_w[0] > 0)
                {
                    tdl_env_tex = &kv.second;
                    break;
                }
        }
    }

    /* 这两个判定要扫源码/遍历 uniforms，如果在三角循环里每三角算一次，
     * aquarium 一帧 5 万个三角就是 5 万次全源码 find —— 实测占掉 draw 时间的绝大部分。
     * 它们只依赖 program 的 uniform 集合，提到 draw 级算一次。 */
    const float draw_uv_scale = program_uv_scale(*p);
    /* 每三角一次 getenv 也会积成每帧十万次环境串扫描，这里一次取定 */
    static const bool s_dbg_sprite = std::getenv("ZCAT_DEBUG_SPRITE") != nullptr;
    /* 这几个调试开关原来写在每顶点/每三角的条件里，getenv 会被调几十万次 */
    static const bool s_dbg_attr = std::getenv("ZCAT_DEBUG_ATTR") != nullptr;
    static const bool s_dbg_pos = std::getenv("ZCAT_DEBUG_POS") != nullptr;
    static const bool s_dbg_flower = std::getenv("ZCAT_DEBUG_FLOWER") != nullptr;
    static const bool s_dbg_cube_draw = std::getenv("ZCAT_DEBUG_CUBE") != nullptr;
    static const bool s_dbg_light = std::getenv("ZCAT_DEBUG_LIGHT") != nullptr;
    static const bool s_dbg_clip = std::getenv("ZCAT_DEBUG_CLIP") != nullptr;
    bool draw_glass_call = false;
    {
        bool cube_s = false, s2d = false, diff = false;
        for(const ZUniform &u : p->uniforms)
        {
            if(u.type == 0x8B60) cube_s = true;
            if(u.type == 0x8B5E)
            {
                s2d = true;
                if(u.name.find("diffuse") != std::string::npos) diff = true;
            }
        }
        draw_glass_call = cube_s && s2d && !diff;
    }
    if(prof2_on())
        g_prof_pre_ms += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - dbg_t0).count();

    for(size_t i = 0; i + 2 < count; i += 3)
    {
        float model[3][3];
        float clip[3][4];
        float normal[3][3] = {{0,0,0}, {0,0,0}, {0,0,0}};
        float colors_front[3][3], colors_back[3][3];
        float uv[3][2] = {{0, 0}, {1, 0}, {0, 1}};
        float tint[3][3] = {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
        float vcolors[3][4];
        int sprite_unit = -1;
        for(int v = 0; v < 3; ++v)
        {
            vcolors[v][0] = fallback_color[0];
            vcolors[v][1] = fallback_color[1];
            vcolors[v][2] = fallback_color[2];
            vcolors[v][3] = fallback_color[3];
            if(attrib_enabled(color_attr))
            {
                float attr[4];
                read_attrib(color_attr, (int) tris[i + (size_t) v], attr);
                vcolors[v][0] = attr[0];
                vcolors[v][1] = attr[1];
                vcolors[v][2] = attr[2];
                vcolors[v][3] = attr[3];
            }
            if(s_dbg_attr && i == 0)
                std::fprintf(stderr, "[zcat-vcolor] v=%d attr=%u col=%.3f,%.3f,%.3f,%.3f\n",
                             v, color_attr, vcolors[v][0], vcolors[v][1], vcolors[v][2], vcolors[v][3]);
        }
        for(int v = 0; v < 3; ++v)
        {
            GLuint idx = tris[i + (size_t) v];
            float a[4];
            read_attrib(pos_attr, (int) idx, a);
            model[v][0] = a[0];
            model[v][1] = a[1];
            model[v][2] = a[2];
            /* field 草地：按 grassVertexShader 的公式把 blade 铺开、做广告牌、加摆动与地形起伏 */
            if(grass_prog)
            {
                float bid[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if(grass_blade_attr != 0xFFFFFFFFu && attrib_enabled(grass_blade_attr))
                    read_attrib(grass_blade_attr, (int) idx, bid);
                float lerp = model[v][1];
                float bwid = grass_bw + (grass_tw - grass_bw) * lerp;
                float ax = model[v][0] * bwid, az = model[v][2] * bwid;
                float rx = grass_vi[0] * ax + grass_vi[8] * az;
                float ry = grass_vi[1] * ax + grass_vi[9] * az;
                float rz = grass_vi[2] * ax + grass_vi[10] * az;
                float xb = bid[0], zb = bid[1], r1 = bid[2], r2 = bid[3];
                float worldOff = grass_w[12] * grass_xw * grass_w[14] * grass_zw;
                float xoff = std::sin(grass_time * grass_xt + r1 + worldOff + xb * 0.3f + std::sin(zb)) * grass_sway;
                float zoff = std::sin(grass_time * grass_zt + r2 + worldOff + zb * 0.1f + std::cos(xb) * 1.3f) * grass_sway;
                float effect = 1.0f - std::cos(3.14159f * 0.5f * lerp);
                float px = rx + xb * grass_sp + xoff * effect + r1 * grass_sp;
                float py = ry + lerp + r1 * grass_hr;
                float pz = rz + zb * grass_sp + zoff * effect + r1 * grass_sp;
                float wpx = grass_w[0] * px + grass_w[4] * py + grass_w[8] * pz + grass_w[12];
                float wpy = grass_w[1] * px + grass_w[5] * py + grass_w[9] * pz + grass_w[13];
                float wpz = grass_w[2] * px + grass_w[6] * py + grass_w[10] * pz + grass_w[14];
                float rr1 = std::fmod(r1 + wpx * grass_r1m + wpz * grass_r2m, 1.0f);
                if(rr1 < 0.0f) rr1 += 1.0f;
                float rr2 = std::fmod(r2 + wpz * grass_r1m + wpx * grass_r2m, 1.0f);
                if(rr2 < 0.0f) rr2 += 1.0f;
                auto circle_wave = [](float cx, float cz, float x, float z, float per) {
                    float dx = x - cx, dz = z - cz;
                    return std::sin(std::sqrt(dx * dx + dz * dz) * per);
                };
                float eb1 = circle_wave(0.0f, 0.0f, wpx, wpz, grass_ep1);
                float eb2 = circle_wave(grass_epx, grass_epz, wpx, wpz, grass_ep2);
                float eb3 = circle_wave(0.0f, 0.0f, wpx + grass_sp, wpz + grass_sp, grass_ep1);
                float eb4 = circle_wave(grass_epx, grass_epz, wpx + grass_sp, wpz + grass_sp, grass_ep2);
                float ebasis = eb2 - eb1;
                float enext  = eb4 - eb3;
                py += ebasis * grass_er;
                model[v][0] = px;
                model[v][1] = py;
                model[v][2] = pz;
                /* v_color：深绿→亮绿按高度插值，叠加随机灰度，再按地形法线方向点乘固定光向 */
                float darkc[3]  = {53.0f / 255.0f, 85.0f / 255.0f, 7.0f / 255.0f};
                float darker[3] = {darkc[0] * 0.5f, darkc[1] * 0.5f, darkc[2] * 0.5f};
                float brigh[3]  = {175.0f / 255.0f, 218.0f / 255.0f, 44.0f / 255.0f};
                float col[3];
                for(int k = 0; k < 3; ++k)
                    col[k] = darkc[k] + (brigh[k] - darkc[k]) * lerp + rr2 * 0.2f;
                float nrm[3] = {0.06f, ebasis * grass_er - enext * grass_er, 0.06f};
                float nl = std::sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
                if(nl > 1e-6f) { nrm[0] /= nl; nrm[1] /= nl; nrm[2] /= nl; }
                float ld[3] = {0.18814417f, 0.94072086f, 0.28221626f};
                float ldot = nrm[0] * ld[0] + nrm[1] * ld[1] + nrm[2] * ld[2];
                for(int k = 0; k < 3; ++k)
                {
                    float c = col[k] + (darker[k] - col[k]) * ldot;
                    if(c < 0.0f) c = 0.0f;
                    if(c > 1.0f) c = 1.0f;
                    vcolors[v][k] = c;
                }
                vcolors[v][3] = 1.0f;
                (void) wpy;
            }
            if(tower_prog)
            {
                float cro[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if(tower_cro_attr != 0xFFFFFFFFu && attrib_enabled(tower_cro_attr))
                    read_attrib(tower_cro_attr, (int) idx, cro);
                float fl[4] = {1.0f, 0.0f, 0.0f, 0.0f};
                if(tower_flag_attr != 0xFFFFFFFFu && attrib_enabled(tower_flag_attr))
                    read_attrib(tower_flag_attr, (int) idx, fl);
                float yoff = std::fmod(cro[1] + tower_row_off, tower_h);
                if(yoff < 0.0f) yoff += tower_h;
                yoff += std::sin(tower_time * 4.0f + cro[0]) * 0.15f;
                model[v][0] = model[v][0] * fl[0];
                model[v][1] = (model[v][1] + yoff) * fl[0];
                model[v][2] = model[v][2] * fl[0];
            }
            if(s_dbg_pos && i == 0)
                std::fprintf(stderr, "[pos] v=%d attr=%u idx=%u a=%.3f,%.3f,%.3f\n",
                             v, pos_attr, idx, a[0], a[1], a[2]);
            if(flower_warp)
            {
                float tcattr[4] = {0,0,0,0};
                if(attrib_enabled(uv_attr)) read_attrib(uv_attr, (int) idx, tcattr);
                float tc = tcattr[0];
                float ang_y = -flower_time + tc * 6.1f;
                float ang_x = -flower_time * 0.6f + tc * 8.1f;
                float ang_z = -flower_time * 0.7f + tc * 7.12f;
                float x0 = a[0], y0 = a[1], z0 = a[2];
                /* rotateY(v, ang_y) */
                float cy = std::cos(ang_y), sy = std::sin(ang_y);
                float x1 = cy * x0 + sy * z0;
                float y1 = y0;
                float z1 = -sy * x0 + cy * z0;
                /* rotateX(v, ang_x) */
                float cx2 = std::cos(ang_x), sx2 = std::sin(ang_x);
                float x2 = x1;
                float y2 = cx2 * y1 + sx2 * z1;
                float z2 = -sx2 * y1 + cx2 * z1;
                /* rotateZ(v, ang_z) */
                float cz = std::cos(ang_z), sz = std::sin(ang_z);
                model[v][0] = cz * x2 + sz * y2;
                model[v][1] = -sz * x2 + cz * y2;
                model[v][2] = z2;
                float mixc[4];
                for(int k = 0; k < 4; ++k)
                    mixc[k] = flower_c1[k] + (flower_c2[k] - flower_c1[k]) * tc;
                float va = mixc[3];
                for(int k = 0; k < 3; ++k) vcolors[v][k] = mixc[k] * va;
                vcolors[v][3] = va * va;
                if(s_dbg_flower)
                {
                    static int s_fl = 0;
                    if(s_fl < 60 && (i < 30 || (i % 600) == 0))
                    {
                        ++s_fl;
                        std::fprintf(stderr, "[flower] i=%zu v=%d tc=(%.3f,%.3f) ang=(%.2f,%.2f,%.2f) "
                                     "in=(%.2f,%.2f,%.2f) out=(%.2f,%.2f,%.2f) c1=(%.3f,%.3f,%.3f,%.3f) "
                                     "c2=(%.3f,%.3f,%.3f,%.3f) mix=(%.3f,%.3f,%.3f,%.3f)\n",
                                     i, v, tcattr[0], tcattr[1], ang_y, ang_x, ang_z,
                                     x0, y0, z0, model[v][0], model[v][1], model[v][2],
                                     flower_c1[0], flower_c1[1], flower_c1[2], flower_c1[3],
                                     flower_c2[0], flower_c2[1], flower_c2[2], flower_c2[3],
                                     mixc[0], mixc[1], mixc[2], mixc[3]);
                    }
                }
            }
            if(sprite_expand)
            {
                float off[4] = {0,0,0,0}, sizev[4] = {0,0,0,0}, rot[4] = {0,0,0,0};
                read_attrib(corner_attr, (int) idx, off);
                read_attrib(sprite_size_attr, (int) idx, sizev);
                read_attrib(rotation_attr, (int) idx, rot);
                float r = rot[0], s = sizev[0];
                float cr = std::cos(r), sr = std::sin(r);
                model[v][0] = a[0] + (off[0] * cr - off[1] * sr) * s;
                model[v][1] = a[1] + (off[0] * sr + off[1] * cr) * s;
                if(s_dbg_sprite && i < 24)
                    std::fprintf(stderr, "[sprite-model] i=%zu v=%d x=%.1f y=%.1f\n",
                                 i, v, model[v][0], model[v][1]);
                if(sprite_atlas)
                {
                    float frame_off[4] = {0,0,0,0}, texsz[4] = {0,0,0,0};
                    float perrow[4] = {0,0,0,0}, frames[4] = {0,0,0,0};
                    float weights[4] = {0,0,0,0};
                    read_attrib(sprite_frame_attr, (int) idx, frame_off);
                    read_attrib(sprite_texsize_attr, (int) idx, texsz);
                    read_attrib(sprite_perrow_attr, (int) idx, perrow);
                    read_attrib(sprite_frames_attr, (int) idx, frames);
                    if(sprite_weights_attr != 0xFFFFFFFFu)
                        read_attrib(sprite_weights_attr, (int) idx, weights);
                    float nframes = frames[0] > 0.0f ? frames[0] : 1.0f;
                    float per_row = perrow[0] > 0.0f ? perrow[0] : 1.0f;
                    float frame = std::fmod(sprite_time_offset + frame_off[0], nframes);
                    if(frame < 0.0f) frame += nframes;
                    float row = std::floor(frame / per_row);
                    float u0 = texsz[0] * (frame - row * per_row);
                    float v0 = texsz[1] * row;
                    uv[v][0] = u0 + texsz[0] * (off[0] + 0.5f);
                    uv[v][1] = v0 + texsz[1] * (off[1] + 0.5f);
                    if(s_dbg_sprite && i == 0)
                    {
                        std::fprintf(stderr, "[sprite-calc] v=%d frame=%.4f\n", v, frame);
                        std::fprintf(stderr, "[sprite-calc] v=%d row=%.4f\n", v, row);
                        std::fprintf(stderr, "[sprite-calc] v=%d u0=%.4f\n", v, u0);
                        std::fprintf(stderr, "[sprite-calc] v=%d uv0=%.4f\n", v, uv[v][0]);
                    }
                    if(v == 0)
                    {
                        int best = 0;
                        for(int k = 1; k < 4; ++k)
                            if(weights[k] > weights[best]) best = k;
                        sprite_unit = best;
                        if(s_dbg_sprite)
                            std::fprintf(stderr,
                                "[sprite-uv] off=%.3f,%.3f size=%.3f frameoff=%.3f texsz=%.4f,%.4f perrow=%.1f nframes=%.1f w=%.1f,%.1f,%.1f,%.1f unit=%d uv=%.4f,%.4f\n",
                                off[0], off[1], sizev[0], frame_off[0], texsz[0], texsz[1],
                                perrow[0], frames[0], weights[0], weights[1], weights[2], weights[3],
                                best, uv[0][0], uv[0][1]);
                    }
                }
            }
            if(lit)
            {
                float nrm[4];
                read_attrib(normal_attr, (int) idx, nrm);
                normal[v][0] = nrm[0];
                normal[v][1] = nrm[1];
                normal[v][2] = nrm[2];
                if(s_dbg_cube_draw && i == 0 && v == 0 && env_reflect_prog)
                    std::fprintf(stderr, "[env-branch] env=%d tex=%p nrm=%.3f,%.3f,%.3f\n",
                                 env_reflect_prog ? 1 : 0, (const void *) tdl_env_tex,
                                 nrm[0], nrm[1], nrm[2]);
                if(tdl_lit)
                {
                    float wp[3];
                    for(int k = 0; k < 3; ++k)
                        wp[k] = tdl_world ? (tdl_world[k]*model[v][0] + tdl_world[4+k]*model[v][1] +
                                             tdl_world[8+k]*model[v][2] + tdl_world[12+k])
                                          : model[v][k];
                    float nw[3];
                    for(int k = 0; k < 3; ++k)
                        nw[k] = tdl_wit ? (tdl_wit[k]*nrm[0] + tdl_wit[4+k]*nrm[1] + tdl_wit[8+k]*nrm[2])
                                        : nrm[k];
                    norm3_fast(nw);
                    float sl[3], sv[3];
                    for(int k = 0; k < 3; ++k)
                    {
                        /* 涓庣潃鑹插櫒涓€鑷达細鍏夋簮鎸変笘鐣岀偣绠楋紝瑙嗙嚎鎸?viewInverse 骞崇Щ鍒楃畻銆?*/
                        sl[k] = tdl_light_pos[k] - wp[k];
                        sv[k] = (tdl_viewinv ? tdl_viewinv[12 + k] : 0.0f) - wp[k];
                    }
                    norm3_fast(sl);
                    norm3_fast(sv);
                    float hv[3] = {sl[0] + sv[0], sl[1] + sv[1], sl[2] + sv[2]};
                    norm3_fast(hv);
                    float nd = std::max(0.0f, nw[0]*sl[0] + nw[1]*sl[1] + nw[2]*sl[2]);
                    float nh = std::max(0.0f, nw[0]*hv[0] + nw[1]*hv[1] + nw[2]*hv[2]);
                    float spec = (nd > 0.0f) ? pow_fast(nh, std::max(1.0f, tdl_shininess)) : 0.0f;
                    for(int k = 0; k < 3; ++k)
                    {
                        float val = tdl_light_color[k] * 0.1f +
                                  0.9f * tdl_light_color[k] *
                                      (nd + tdl_spec_color[k] * spec * tdl_spec_factor);
                        if(val < 0.0f) val = 0.0f;
                        if(val > 1.0f) val = 1.0f;
                        colors_front[v][k] = val;
                        colors_back[v][k] = val;
                    }
                }
                else if(env_reflect_prog && tdl_env_tex)
                {
                    float wp[3];
                    for(int k = 0; k < 3; ++k)
                        wp[k] = tdl_world ? (tdl_world[k]*model[v][0] + tdl_world[4+k]*model[v][1] +
                                             tdl_world[8+k]*model[v][2] + tdl_world[12+k])
                                          : model[v][k];
                    float nw[3];
                    for(int k = 0; k < 3; ++k)
                        nw[k] = tdl_wit ? (tdl_wit[k]*nrm[0] + tdl_wit[4+k]*nrm[1] + tdl_wit[8+k]*nrm[2])
                                        : nrm[k];
                    norm3_fast(nw);
                    float sv[3];
                    for(int k = 0; k < 3; ++k)
                        sv[k] = (tdl_viewinv ? tdl_viewinv[12 + k] : 0.0f) - wp[k];
                    norm3_fast(sv);
                    float dv = sv[0]*nw[0] + sv[1]*nw[1] + sv[2]*nw[2];
                    float dir[3] = {2.0f*dv*nw[0] - sv[0], 2.0f*dv*nw[1] - sv[1], 2.0f*dv*nw[2] - sv[2]};
                    unsigned char q[4] = {0, 0, 0, 255};
                    sample_cube(*tdl_env_tex, dir, q);
                    if(s_dbg_cube_draw && i == 0 && v == 0)
                        std::fprintf(stderr,
                                     "[env-sample] dir=%.2f,%.2f,%.2f q=%d,%d,%d face0w=%d selected=%u "
                                     "f4size=%zu f4px=%d,%d,%d\n",
                                     dir[0], dir[1], dir[2], q[0], q[1], q[2],
                                     tdl_env_tex->face_w[0], texture,
                                     tdl_env_tex->faces[4].size(),
                                     tdl_env_tex->faces[4].empty() ? -1 : (int) tdl_env_tex->faces[4][0],
                                     tdl_env_tex->faces[4].empty() ? -1 : (int) tdl_env_tex->faces[4][1],
                                     tdl_env_tex->faces[4].empty() ? -1 : (int) tdl_env_tex->faces[4][2]);
                    for(int k = 0; k < 3; ++k)
                    {
                        float val = (float) q[k] / 255.0f;
                        colors_front[v][k] = val;
                        colors_back[v][k] = val;
                    }
                }
                else if(blob_shade)
                {
                    float nw[3] = {nrm[0], nrm[1], nrm[2]};
                    norm3_fast(nw);
                    if(blob_world)
                    {
                        float t[3];
                        for(int k = 0; k < 3; ++k)
                            t[k] = blob_world[k]*nw[0] + blob_world[4+k]*nw[1] + blob_world[8+k]*nw[2];
                        float tl = std::sqrt(t[0]*t[0] + t[1]*t[1] + t[2]*t[2]);
                        if(tl > 1e-6f) { nw[0] = t[0]/tl; nw[1] = t[1]/tl; nw[2] = t[2]/tl; }
                    }
                    float eye[3] = {-nw[0], -nw[1], -nw[2]};
                    if(blob_worldview)
                    {
                        for(int k = 0; k < 3; ++k)
                            eye[k] = -(blob_worldview[k]*model[v][0] + blob_worldview[4+k]*model[v][1] +
                                       blob_worldview[8+k]*model[v][2] + blob_worldview[12+k]);
                        float el = std::sqrt(eye[0]*eye[0] + eye[1]*eye[1] + eye[2]*eye[2]);
                        if(el > 1e-6f) { eye[0] /= el; eye[1] /= el; eye[2] /= el; }
                    }
                    float ld[3] = {blob_light_dir[0], blob_light_dir[1], blob_light_dir[2]};
                    float ll = std::sqrt(ld[0]*ld[0] + ld[1]*ld[1] + ld[2]*ld[2]);
                    if(ll > 1e-6f) { ld[0] /= ll; ld[1] /= ll; ld[2] /= ll; }
                    float nd = std::max(0.0f, nw[0]*ld[0] + nw[1]*ld[1] + nw[2]*ld[2]);
                    float h[3] = {eye[0] + ld[0], eye[1] + ld[1], eye[2] + ld[2]};
                    float hl = std::sqrt(h[0]*h[0] + h[1]*h[1] + h[2]*h[2]);
                    if(hl > 1e-6f) { h[0] /= hl; h[1] /= hl; h[2] /= hl; }
                    float glare = std::max(0.0f, nw[0]*h[0] + nw[1]*h[1] + nw[2]*h[2]);
                    glare = std::pow(glare, 64.0f);
                    float up_t = (nw[1] + 1.0f) * 0.5f;
                    for(int k = 0; k < 3; ++k)
                    {
                        float amb = blob_amb_dn[k] + (blob_amb_up[k] - blob_amb_dn[k]) * up_t;
                        float fin = amb + nd * blob_light_col[k] + glare;
                        if(fin < 0.0f) fin = 0.0f;
                        float out = std::sqrt(fin);
                        if(out > 1.0f) out = 1.0f;
                        colors_front[v][k] = out;
                        colors_back[v][k] = out;
                    }
                }
                else
                {
                    lit_vertex_color(mm, model[v], normal[v], false, colors_front[v]);
                    lit_vertex_color(mm, model[v], normal[v], true, colors_back[v]);
                }
                if(s_dbg_light && i == 0 && v == 0)
                {
                    std::fprintf(stderr, "[zcat-light] pos=%.3f,%.3f,%.3f nrm=%.3f,%.3f,%.3f mm0=%.3f,%.3f,%.3f,%.3f front=%.3f\n",
                                 model[v][0], model[v][1], model[v][2],
                                 normal[v][0], normal[v][1], normal[v][2],
                                 mm[0], mm[4], mm[8], mm[12], colors_front[v][0]);
                }
            }
            if(use_texture)
            {
                if(lit)
                {
                    /* App5 濡€崇€烽敍姝璷cation 1 = normal閿涘ocation 2 = UV閿?                     * 妞ゅ墎鍋ｆ０婊嗗娑撳秴鐡ㄩ崷顭掔礉缁惧湱鎮婇惄瀛樺复閸滃矂銆婇悙鐟板帨閻撗呮祲娑旀ǜ鈧?*/
                    if(!sprite_atlas && has_uv_attr && attrib_enabled(uv_attr))
                    {
                        float uvattr[4];
                        read_attrib(uv_attr, (int) idx, uvattr);
                        uv[v][0] = uvattr[0];
                        uv[v][1] = uvattr[1];
                    }
                }
                else
                {
                    if(!sprite_atlas && has_uv_attr && attrib_enabled(uv_attr))
                    {
                        float uvattr[4];
                        read_attrib(uv_attr, (int) idx, uvattr);
                        uv[v][0] = uvattr[0];
                        uv[v][1] = uvattr[1];
                    }
                    if(attrib_enabled(color_attr))
                    {
                        float tintattr[4];
                        read_attrib(color_attr, (int) idx, tintattr);
                        tint[v][0] = tintattr[0];
                        tint[v][1] = tintattr[1];
                        tint[v][2] = tintattr[2];
                    }
                }
            }
            float x = model[v][0], y = model[v][1], z = model[v][2], w = 1.0f;
            float cx, cy, cz, cw;
            if(!has_mvp && view2)
            {
                cx = view2[0] * x + view2[4] * y;
                cy = view2[1] * x + view2[5] * y;
                cz = 0.0f;
                cw = 1.0f;
            }
            else if(!has_mvp && !view2 &&
                    (std::fabs(x) > 1.5f || std::fabs(y) > 1.5f) &&
                    x >= -0.25f * (float) t.width && x <= 1.25f * (float) t.width &&
                    y >= -0.25f * (float) t.height && y <= 1.25f * (float) t.height)
            {
                /* 2D 鐫€鑹插櫒锛坰prites锛夌洿鎺ョ敤鍍忕礌鍧愭爣锛岄《鐐圭潃鑹插櫒鍦?GPU 绔?
                 * 鐢?u_screenDims 鍙樻崲锛涜繖閲屾病鏈夎窇椤剁偣鐫€鑹插櫒锛岄€€鍖栨垚灞忓箷鏄犲皠銆?*/
                cx = 2.0f * x / (float) std::max(1, t.width) - 1.0f;
                cy = 1.0f - 2.0f * y / (float) std::max(1, t.height);
                cz = 0.0f;
                cw = 1.0f;
            }
            else
            {
                const float *m = mvp;
                cx = m[0] * x + m[4] * y + m[8] * z + m[12] * w;
                cy = m[1] * x + m[5] * y + m[9] * z + m[13] * w;
                cz = m[2] * x + m[6] * y + m[10] * z + m[14] * w;
                cw = m[3] * x + m[7] * y + m[11] * z + m[15] * w;
            }
            if(s_dbg_clip && i < 2)
                std::fprintf(stderr, "[zcat-clip] model=(%.3f,%.3f,%.3f) clip=(%.3f,%.3f,%.3f,%.3f)\n",
                             model[v][0], model[v][1], model[v][2], cx, cy, cz, cw);
            clip[v][0] = cx;
            clip[v][1] = cy;
            clip[v][2] = cz;
            clip[v][3] = cw;
        }
        /* columns 的阴影写入 pass：逐像素算 gl_FragCoord.z/gl_FragCoord.w 并打包进 RGBA */
        if(shadow_write_prog)
        {
            draw_shadow_map(clip, t);
            continue;
        }
        /* columns 的阴影读取 pass：按 lightViewProjection*(world*pos) 逐顶点算 v_lightCoord */
        float shadow_lc[3][4];
        const float (*shadow_lc_ptr)[4] = nullptr;
        if(shadow_read_prog && shadow_tex && shadow_light_vp)
        {
            const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            const float *wmat = tdl_world ? tdl_world : ident;
            for(int k = 0; k < 3; ++k)
            {
                float wx = wmat[0] * model[k][0] + wmat[4] * model[k][1] + wmat[8] * model[k][2] + wmat[12];
                float wy = wmat[1] * model[k][0] + wmat[5] * model[k][1] + wmat[9] * model[k][2] + wmat[13];
                float wz = wmat[2] * model[k][0] + wmat[6] * model[k][1] + wmat[10] * model[k][2] + wmat[14];
                const float *L = shadow_light_vp;
                shadow_lc[k][0] = L[0] * wx + L[4] * wy + L[8] * wz + L[12];
                shadow_lc[k][1] = L[1] * wx + L[5] * wy + L[9] * wz + L[13];
                shadow_lc[k][2] = L[2] * wx + L[6] * wy + L[10] * wz + L[14];
                shadow_lc[k][3] = L[3] * wx + L[7] * wy + L[11] * wz + L[15];
            }
            shadow_lc_ptr = shadow_lc;
        }
        if(sprite_expand && s_dbg_sprite)
        {
            float mnx = model[0][0], mxx = model[0][0], mny = model[0][1], mxy = model[0][1];
            for(int k = 1; k < 3; ++k)
            {
                mnx = std::min(mnx, model[k][0]); mxx = std::max(mxx, model[k][0]);
                mny = std::min(mny, model[k][1]); mxy = std::max(mxy, model[k][1]);
            }
            if(mxx - mnx > 260.0f || mxy - mny > 260.0f)
                std::fprintf(stderr, "[sprite-big] i=%zu w=%.1f h=%.1f x=%.1f..%.1f y=%.1f..%.1f\n",
                             i, mxx - mnx, mxy - mny, mnx, mxx, mny, mxy);
        }
        if(s_dbg_sprite && i == 0)
        {
            std::fprintf(stderr, "[sprite-final] u0=%.4f v0=%.4f\n", uv[0][0], uv[0][1]);
            std::fprintf(stderr, "[sprite-final] u1=%.4f v1=%.4f\n", uv[1][0], uv[1][1]);
            std::fprintf(stderr, "[sprite-final] u2=%.4f v2=%.4f\n", uv[2][0], uv[2][1]);
            std::fprintf(stderr, "[sprite-final] unit=%d\n", sprite_unit);
        }
        if(lit)
        {
            /* 绔嬫柟浣撹创鍥撅紙samplerCube锛夋病鏈?2D 鏁版嵁锛岃嫢褰撴垚鏅€氳创鍥惧幓涔樹細鐩存帴涔樻垚榛戯紝
             * 鐜鍙嶅皠/澶╃┖鐩掕繖绫荤▼搴忓繀椤昏烦杩囧畠銆?*/
            const ZTexture *lit_tex = (use_texture && tit != g_ctx.textures.end() &&
                                       !tit->second.is_cube) ? &tit->second : nullptr;
            /* 玻璃/水那一遍同时挂 samplerCube 与 sampler2D、却没有 diffuse：
             * 它的 alpha 由着色器按反射亮度算，引擎算不出来就按稀薄水膜给 150，
             * 否则整个鱼缸会被这块不透明玻璃盖死（之前整屏只有一层渐变）。 */
            draw_lit(*p, model, clip, normal, colors_front, colors_back, t,
                     lit_tex, uv, draw_uv_scale, draw_glass_call ? 150.0f : 255.0f,
                     shadow_lc_ptr, shadow_tex);
        }
        else if(!frag_vertex_color_only(*p) &&
                ((textured && tit != g_ctx.textures.end()) || frag_plan_ok(*p)))
        {
            /* 娌℃湁璐村浘浣嗙墖鍏冪潃鑹插櫒鑳借锛堢函鑹?/ uniform 鏌撹壊杩欎竴绫伙級锛氱粰涓€寮?1脳1
             * 鐧藉簳璧板悓涓€鏉″厜鏍呰矾寰勶紝鑰屼笉鏄帀杩涚敾瀹堕槦鍒楁寜椤剁偣鑹茬硦涓€閬嶃€?*/
            static ZTexture s_frag_white;
            if(s_frag_white.data.empty())
            {
                s_frag_white.width = s_frag_white.height = 1;
                s_frag_white.data.assign(4, 255);
                s_frag_white.min_filter = s_frag_white.mag_filter = GL_NEAREST;
            }
            const bool has_tex = (textured && tit != g_ctx.textures.end());
            const ZTexture *draw_tex = has_tex ? &tit->second : &s_frag_white;
            const ZTexture *draw_tex2 = sampler_texture(*p, 1);
            if(sprite_unit >= 0)
            {
                const ZTexture *st = bound_texture_at_unit(sprite_unit);
                if(!st) st = sampler_texture_unit(*p, sprite_unit);
                if(st) draw_tex = st;
                draw_tex2 = nullptr;
            }
            if(std::getenv("ZCAT_DEBUG_FIRSTPIX"))
            {
                static int s_dt = 0;
                if(s_dt < 120)
                {
                    ++s_dt;
                    std::fprintf(stderr, "[drawtex] %d prog=%u tex=%u(%dx%d) slots=%u,%u\n", s_dt,
                                 g_ctx.current_program, texture, draw_tex->width, draw_tex->height,
                                 g_ctx.bound_texture[0], g_ctx.bound_texture[1]);
                }
            }
            draw_textured(*p, *draw_tex, gain, clip, uv, tint, t, draw_tex2,
                          shadow_lc_ptr, shadow_tex);
        }
        else
            g_ctx.painter.add_triangle(t, model, clip, p->color, vcolors);
    }
    (void) mode;
    (void) indexed;
    if(std::getenv("ZCAT_DEDICATED_STATS"))
    {
        static int s_dedn = 0;
        if(s_dedn < 400)
        {
            ++s_dedn;
            std::fprintf(stderr, "[zcat-dedicated] prog=%u glsl=%d mode=0x%x n=%zu reason=%s\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0,
                         (unsigned) mode, indices.size(), p->glsl ? "unrouted" : "no-glsl");
        }
    }
    if(generic_on() && generic_dbg())
    {
        static int s_skipdbg = 0;
        if(s_skipdbg < 24)
        {
            ++s_skipdbg;
            std::fprintf(stderr, "[zcat-skip] prog=%u glsl=%d mode=0x%x n=%zu\n",
                         (unsigned) g_ctx.current_program, p->glsl ? 1 : 0, (unsigned) mode, indices.size());
        }
    }
    if(std::getenv("ZCAT_DEBUG_DRAW"))
    {
        auto dbg_t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(dbg_t1 - dbg_t0).count();
        std::fprintf(stderr, "[zcat-time] tris=%zu lit=%d tex=%d texpx=%zu ms=%.1f\n",
                     count / 3, lit ? 1 : 0, textured ? 1 : 0, s_tex_pass_pixels, ms);
    }
    flush();
    if(std::getenv("ZCAT_DEBUG_DRAW") && g_ctx.bound_framebuffer == 0 && t.pixels && t.width > 0 && t.height > 0)
        std::fprintf(stderr, "[zcat-default] center=%08x\n",
                     t.pixels[(size_t) (t.height / 2) * (size_t) t.width + (size_t) (t.width / 2)]);
}

static void set_info_log(char *dst, GLsizei buf_size, GLsizei *length, const char *text)
{
    if(!dst || buf_size <= 0) return;
    GLsizei n = (GLsizei) std::strlen(text);
    n = std::min(n, (GLsizei) (buf_size - 1));
    std::memcpy(dst, text, (size_t) n);
    dst[n] = '\0';
    if(length) *length = n;
}

} // namespace

struct zgl_context
{
    void *impl = nullptr;
};

extern "C" {

static zgl_context *g_default = nullptr;

static void init_context(ZGles &s, int width, int height)
{
    s = ZGles{};
    s.width = width;
    s.height = height;
    s.default_fb.resize(width, height);
    s.default_fb.clear(0u);
    s.viewport[0] = s.viewport[1] = 0;
    s.viewport[2] = width;
    s.viewport[3] = height;
    s.painter.configure(false, false, true);
    s.ready = true;
}

zgl_context *zglCreateContextHandle(int width, int height)
{
    if(width <= 0 || height <= 0) return nullptr;
    zgl_context *h = new zgl_context;
    h->impl = new ZGles;
    init_context(*static_cast<ZGles *>(h->impl), width, height);
    return h;
}

void zglDestroyContextHandle(zgl_context *h)
{
    if(!h) return;
    if(g_current_handle == h)
    {
        g_current_handle = nullptr;
        g_ptr = nullptr;
    }
    delete static_cast<ZGles *>(h->impl);
    h->impl = nullptr;
    if(g_default == h) g_default = nullptr;
    delete h;
}

void zglMakeCurrent(zgl_context *h)
{
    if(!h || !h->impl) return;
    g_current_handle = h;
    g_ptr = static_cast<ZGles *>(h->impl);
    ensure_init();
}

zgl_context *zglGetCurrentContext(void)
{
    return g_current_handle;
}

int zglResizeContext(zgl_context *h, int width, int height)
{
    if(!h || !h->impl || width <= 0 || height <= 0) return 0;
    ZGles &s = *static_cast<ZGles *>(h->impl);
    s.width = width;
    s.height = height;
    s.default_fb.resize(width, height);
    s.default_fb.clear(0u);
    s.viewport[0] = s.viewport[1] = 0;
    s.viewport[2] = width;
    s.viewport[3] = height;
    s.painter.release_depth();
    s.lit_depth.clear();
    s.rgba.clear();
    return 1;
}

int zglCreateContext(int width, int height)
{
    if(width <= 0 || height <= 0) return 0;
    if(g_default) zglDestroyContextHandle(g_default);
    g_default = zglCreateContextHandle(width, height);
    if(!g_default) return 0;
    zglMakeCurrent(g_default);
    return 1;
}

void zglDestroyContext()
{
    if(g_default) zglDestroyContextHandle(g_default);
    else if(g_current_handle) zglDestroyContextHandle(g_current_handle);
    g_ptr = nullptr;
    g_current_handle = nullptr;
}

int zglContextReady() { return g_ctx.ready ? 1 : 0; }
int zglGetWidth() { return g_ctx.width; }
int zglGetHeight() { return g_ctx.height; }

const unsigned char *zglGetPixels(int *width, int *height)
{
    ensure_init();
    flush();
    {
        Target fbt = make_target(g_ctx.width, g_ctx.height, g_ctx.default_fb.pixels.data());
        rscale_resolve(fbt);
    }
    size_t need = (size_t) g_ctx.width * (size_t) g_ctx.height * 4;
    if(g_ctx.rgba.size() != need) g_ctx.rgba.resize(need);
    for(int y = 0; y < g_ctx.height; ++y)
    {
        for(int x = 0; x < g_ctx.width; ++x)
        {
            uint32_t p = g_ctx.default_fb.pixels[(size_t) y * (size_t) g_ctx.width + (size_t) x];
            unsigned char *q = g_ctx.rgba.data() + ((size_t) y * (size_t) g_ctx.width + (size_t) x) * 4;
            q[0] = (unsigned char) ((p >> 24) & 0xFFu);
            q[1] = (unsigned char) ((p >> 16) & 0xFFu);
            q[2] = (unsigned char) ((p >> 8) & 0xFFu);
            q[3] = (unsigned char) (p & 0xFFu);
        }
    }
    if(width) *width = g_ctx.width;
    if(height) *height = g_ctx.height;
    return g_ctx.rgba.data();
}

/* ---------------- GLES2 閺嶇绺鹃悩鑸碘偓?---------------- */

GL_APICALL void GL_APIENTRY glActiveTexture(GLenum texture)
{
    if(texture < GL_TEXTURE0 || texture >= GL_TEXTURE0 + 8)
    {
        set_error(GL_INVALID_ENUM);
        return;
    }
    g_ctx.active_texture = texture - GL_TEXTURE0;
}
static std::unordered_map<unsigned, GLuint> g_target_bind;

static bool buf_target_extra(GLenum t)
{
    return t == GL_UNIFORM_BUFFER || t == GL_PIXEL_PACK_BUFFER || t == GL_PIXEL_UNPACK_BUFFER ||
           t == GL_COPY_READ_BUFFER || t == GL_COPY_WRITE_BUFFER || t == GL_TRANSFORM_FEEDBACK_BUFFER ||
           t == GL_SHADER_STORAGE_BUFFER || t == GL_ATOMIC_COUNTER_BUFFER;
}
static GLuint buf_id_of(GLenum t)
{
    if(t == GL_ARRAY_BUFFER) return g_ctx.bound_array_buffer;
    if(t == GL_ELEMENT_ARRAY_BUFFER) return g_ctx.bound_element_buffer;
    auto it = g_target_bind.find((unsigned) t);
    return it == g_target_bind.end() ? 0 : it->second;
}

GL_APICALL void GL_APIENTRY glBindBuffer(GLenum target, GLuint buffer)
{
    if(target == GL_ELEMENT_ARRAY_BUFFER) { g_ctx.bound_element_buffer = buffer; vao().element_buffer = buffer; }
    else if(target == GL_ARRAY_BUFFER) g_ctx.bound_array_buffer = buffer;
    else if(buf_target_extra(target)) g_target_bind[(unsigned) target] = buffer;
    else set_error(GL_INVALID_ENUM);
}
/* 调试：ZCAT_DUMP_FB="3"（逗号列表）。某个离屏帧缓冲被切走时，把它的颜色缓冲
 * 存成 build/_dump/fb<id>_<n>.bmp（24 位 BMP，不引外部编码器），直接看中间 pass
 * （bloom / 阴影贴图）画成什么样。目录要先建好。 */
static void dump_fb_bmp(const ZFramebuffer &f, GLuint id)
{
    static int s_count = 0;
    if(s_count >= 80 || f.width <= 0 || f.height <= 0 || f.fb.pixels.empty()) return;
    Target t = make_target(f.width, f.height, const_cast<uint32_t *>(f.fb.pixels.data()));
    const int w = f.width, h = f.height;
    const size_t stride = ((size_t) w * 3 + 3) & ~(size_t) 3;
    std::vector<unsigned char> body(stride * (size_t) h, 0);
    for(int y = 0; y < h; ++y)
    {
        unsigned char *row = &body[(size_t) (h - 1 - y) * stride]; /* BMP 自下而上 */
        for(int x = 0; x < w; ++x)
        {
            unsigned char r, g, b, a;
            t.unpack(f.fb.pixels[(size_t) y * (size_t) w + (size_t) x], &r, &g, &b, &a);
            row[x * 3 + 0] = b;
            row[x * 3 + 1] = g;
            row[x * 3 + 2] = r;
        }
    }
    char path[256];
    std::snprintf(path, sizeof(path), "build/_dump/fb%u_%d.bmp", id, s_count);
    FILE *fp = std::fopen(path, "wb");
    if(!fp) return;
    unsigned char head[54] = {0};
    const unsigned char hdr[2] = {'B', 'M'};
    head[0] = hdr[0]; head[1] = hdr[1];
    unsigned file_size = (unsigned) (54 + body.size());
    head[2] = (unsigned char) (file_size & 0xFF); head[3] = (unsigned char) ((file_size >> 8) & 0xFF);
    head[4] = (unsigned char) ((file_size >> 16) & 0xFF); head[5] = (unsigned char) ((file_size >> 24) & 0xFF);
    head[10] = 54;
    head[14] = 40;
    head[18] = (unsigned char) (w & 0xFF); head[19] = (unsigned char) ((w >> 8) & 0xFF);
    head[22] = (unsigned char) (h & 0xFF); head[23] = (unsigned char) ((h >> 8) & 0xFF);
    head[26] = 1; head[28] = 24;
    std::fwrite(head, 1, 54, fp);
    std::fwrite(body.data(), 1, body.size(), fp);
    std::fclose(fp);
    std::fprintf(stderr, "[dump-fb] %s %dx%d\n", path, w, h);
    ++s_count;
}

GL_APICALL void GL_APIENTRY glBindFramebuffer(GLenum target, GLuint framebuffer)
{
    flush();
    /* 鐠佹澘缍?READ_FRAMEBUFFER 娓?glBlitFramebuffer/glReadPixels 娴ｈ法鏁ら敍?     * 濞撳弶鐓嬮惄顔界垼娴犲秶鏁?DRAW/FRAMEBUFFER 缂佹垵鐣鹃崘鍐茬暰閵嗕精pp6 閸?blit 閸撳秳绱伴幎?     * GL_FRAMEBUFFER 闁插秵鏌婄紒鎴濆煂 0閿涘矁绻栭柌灞肩箽閻ｆ瑦娓舵潻鎴滅濞嗭繝娼?0 閻ㄥ嫯顕扮紒鎴濈暰閿?     * 娴?source/destination 閸掑棛顬囬惃鍕暏娓氬绮涢懗鑺ュ瘻妫板嫭婀￠幍褑顢戦妴?*/
    if(target == 0x8CA8u /* GL_READ_FRAMEBUFFER */)
    {
        if(framebuffer) g_ctx.last_read_framebuffer = framebuffer;
        return;
    }
    if(g_ctx.bound_framebuffer && g_ctx.bound_framebuffer != framebuffer)
    {
        auto old = g_ctx.framebuffers.find(g_ctx.bound_framebuffer);
        if(old != g_ctx.framebuffers.end())
        {
            {
                Target ot = make_target(old->second.width, old->second.height,
                                        old->second.fb.pixels.data());
                rscale_resolve(ot);
            }
            sync_framebuffer_texture(old->second);
            /* 把离屏 pass 的深度缓冲快照下来：columns 这类“深度贴图”页面在下一 pass
             * 采样深度做阴影，而主 pass 一开始深度缓冲就会按画布尺寸重建。 */
            const size_t want = (size_t) std::max(0, old->second.width) *
                                (size_t) std::max(0, old->second.height);
            if(want > 0 && g_ctx.lit_depth.size() == want)
            {
                g_shadow_depth = g_ctx.lit_depth;
                g_shadow_depth_w = old->second.width;
                g_shadow_depth_h = old->second.height;
            }
            if(const char *dump = std::getenv("ZCAT_DUMP_FB"))
            {
                std::string list = dump, want = std::to_string((unsigned long) g_ctx.bound_framebuffer);
                size_t pos = 0;
                bool hit = false;
                while(pos <= list.size())
                {
                    size_t comma = list.find(',', pos);
                    std::string item = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                    if(item == want) { hit = true; break; }
                    if(comma == std::string::npos) break;
                    pos = comma + 1;
                }
                if(hit) dump_fb_bmp(old->second, g_ctx.bound_framebuffer);
            }
        }
    }
    /* 深度缓冲按目标隔离：GL 语义里每个帧缓冲有自己的深度附件，我们只有一份
     * g_ctx.lit_depth，所以切目标时把旧目标的存回、把新目标的取回。缺了这段，
     * 尺寸相同的 FBO 和主画布会共用同一份深度（dynamic-cubemap-lower-res：
     * 256x256 画布 + 256x256 立方体贴图），主画布沿用最后一张立方体面的深度，
     * 整屏 z-fail 成黑屏。 */
    {
        const GLuint prev = g_ctx.bound_framebuffer;
        size_t       prev_n = 0;
        if(prev)
        {
            auto it = g_ctx.framebuffers.find(prev);
            if(it != g_ctx.framebuffers.end() && it->second.width > 0 && it->second.height > 0)
            {
                prev_n = (size_t) it->second.width * (size_t) it->second.height;
                if(g_ctx.lit_depth.size() == prev_n) it->second.lit_depth = g_ctx.lit_depth;
            }
        }
        else
        {
            prev_n = (size_t) std::max(0, g_ctx.width) * (size_t) std::max(0, g_ctx.height);
            if(prev_n > 0 && g_ctx.lit_depth.size() == prev_n)
                g_ctx.default_lit_depth = g_ctx.lit_depth;
        }
        size_t                            next_n = 0;
        const std::vector<unsigned short> *src    = nullptr;
        if(framebuffer)
        {
            auto it = g_ctx.framebuffers.find(framebuffer);
            if(it != g_ctx.framebuffers.end())
            {
                next_n = (size_t) std::max(0, it->second.width) * (size_t) std::max(0, it->second.height);
                if(next_n > 0 && it->second.lit_depth.size() == next_n) src = &it->second.lit_depth;
            }
        }
        else
        {
            next_n = (size_t) std::max(0, g_ctx.width) * (size_t) std::max(0, g_ctx.height);
            if(next_n > 0 && g_ctx.default_lit_depth.size() == next_n) src = &g_ctx.default_lit_depth;
        }
        if(src) g_ctx.lit_depth = *src;
        else if(next_n > 0) { g_ctx.lit_depth.assign(next_n, 0xffffu); g_hiz_dirty = true; }
        else g_ctx.lit_depth.clear();
    }

    g_ctx.bound_framebuffer = framebuffer;
    if(framebuffer)
    {
        ZFramebuffer &f = g_ctx.framebuffers[framebuffer];
        if(f.width <= 0 || f.height <= 0) { f.width = g_ctx.width; f.height = g_ctx.height; }
        f.fb.resize(f.width, f.height);
    }
}
GL_APICALL void GL_APIENTRY glBindRenderbuffer(GLenum, GLuint renderbuffer) { g_ctx.bound_renderbuffer = renderbuffer; }
GL_APICALL void GL_APIENTRY glBindTexture(GLenum target, GLuint texture)
{
    /* WebGL2 娴兼氨绮︾€?TEXTURE_3D / TEXTURE_2D_ARRAY閿涙稑缍嬮崜?ZCat 閸欘亪鍣伴弽?2D閿?     * 鏉╂瑩鍣烽幒銉ュ綀鏉╂瑤绨?target 楠炴湹绻氶幐?2D 缂佹垵鐣炬稉宥呭綁閿涘矂浼╅崗宥嗗Ω閸氬牊纭堕惃?WebGL2 鐠嬪啰鏁ら幎銉﹀灇 INVALID_ENUM閵?*/
    /* GLES 3.x：3D 贴图按 2D 绑定点管理（采样按层切片后续接入通用着色路径），
     * GL_TEXTURE_2D_ARRAY 暂不支持。 */
    if(target == 0x8C1Au /* GL_TEXTURE_2D_ARRAY */)
        return;
    if(target == GL_TEXTURE_3D)
    {
        if(texture)
        {
            auto it3 = g_ctx.textures.find(texture);
            if(it3 == g_ctx.textures.end()) { set_error(GL_INVALID_OPERATION); return; }
            it3->second.ever_bound = true;
        }
        g_ctx.bound_texture[g_ctx.active_texture] = texture;
        es3_apply_sampler(g_ctx.active_texture);
        return;
    }
    if(target != GL_TEXTURE_2D && target != 0x8513u /* GL_TEXTURE_CUBE_MAP */)
    {
        set_error(GL_INVALID_ENUM);
        return;
    }
    if(texture)
    {
        auto it = g_ctx.textures.find(texture);
        if(it == g_ctx.textures.end())
        {
            set_error(GL_INVALID_OPERATION);
            return;
        }
        it->second.ever_bound = true;
    }
    if(target == 0x8513u) g_ctx.bound_cube[g_ctx.active_texture] = texture;
    else g_ctx.bound_texture[g_ctx.active_texture] = texture;
    es3_apply_sampler(g_ctx.active_texture);
}
GL_APICALL void GL_APIENTRY glBlendFunc(GLenum src, GLenum dst)
{
    g_ctx.blend_src = src;
    g_ctx.blend_dst = dst;
}
GL_APICALL void GL_APIENTRY glBlendFuncSeparate(GLenum src, GLenum dst, GLenum, GLenum)
{
    g_ctx.blend_src = src;
    g_ctx.blend_dst = dst;
}
GL_APICALL void GL_APIENTRY glBlendColor(GLfloat, GLfloat, GLfloat, GLfloat) {}
GL_APICALL void GL_APIENTRY glBlendEquation(GLenum) {}
GL_APICALL void GL_APIENTRY glBlendEquationSeparate(GLenum, GLenum) {}
static long long g_stat_bufdata = 0, g_stat_bufbytes = 0;
static long long g_stat_idxc = 0;
static long long g_stat_subdata = 0, g_stat_subbytes = 0;
static long long g_stat_drawc = 0, g_stat_uniformc = 0, g_stat_texc = 0;
static double g_stat_glms = 0.0;
struct ZStatTimer
{
    std::chrono::steady_clock::time_point t0;
    ZStatTimer() : t0(std::chrono::steady_clock::now()) {}
    ~ZStatTimer()
    {
        g_stat_glms += std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - t0).count();
    }
};
static void stat_flush(const char *why)
{
    if(!std::getenv("ZCAT_CALL_STATS")) return;
    std::fprintf(stderr, "[calls] %s draw=%lld idx=%lld tri=%.0f uniforms=%lld buf=%lld/%lldKB sub=%lld/%lldKB raster=%.1fms static=%lld/%d pass=%d\n",
                 why, g_stat_drawc, g_stat_idxc, (double) g_stat_idxc / 3.0,
                 g_stat_uniformc, g_stat_bufdata, g_stat_bufbytes / 1024,
                 g_stat_subdata, g_stat_subbytes / 1024, g_stat_glms,
                 g_static_skipped, g_draw_idx, (int) g_static_pass);
    if(std::getenv("ZCAT_DEBUG_SEG"))
    {
        std::fprintf(stderr, "[zcat-split] seg=%.1fms item=%.1fms blocks=%lld a=%.1f b=%.1f c=%.1f\n",
                     g_zc_seg_ms, g_zc_item_ms, g_zc_item_n, g_seg_a, g_seg_b, g_seg_c);
        g_zc_seg_ms = g_zc_item_ms = 0.0;
        g_zc_item_n = 0;
        g_seg_a = g_seg_b = g_seg_c = 0.0;
    }
    g_stat_bufdata = g_stat_bufbytes = g_stat_drawc = g_stat_uniformc = g_stat_texc = 0;
    g_stat_idxc = 0;
    g_stat_subdata = g_stat_subbytes = 0;
    g_stat_glms = 0.0;
    if(zc_time_on())
    {
        std::fprintf(stderr, "[zcat-time] fit n=%d %.2fms  prim n=%d %.2fms\n",
                     g_zc_fit_n, g_zc_fit_ms, g_zc_prim_n, g_zc_prim_ms);
        g_zc_fit_ms = g_zc_prim_ms = 0.0;
        g_zc_fit_n = g_zc_prim_n = 0;
    }
}

GL_APICALL void GL_APIENTRY glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    ++g_attr_epoch;
    if(std::getenv("ZCAT_CALL_STATS")) { ++g_stat_bufdata; g_stat_bufbytes += (long long) size; }
    if(target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER && !buf_target_extra(target))
    {
        set_error(GL_INVALID_ENUM);
        return;
    }
    if(size < 0)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    GLuint name = buf_id_of(target);
    ZBuffer &b = g_ctx.buffers[name];
    b.usage = usage;
    b.data.resize((size_t) size);
    if(data && size > 0) std::memcpy(b.data.data(), data, (size_t) size);
    else if(!data) std::memset(b.data.data(), 0, (size_t) size);
}
GL_APICALL void GL_APIENTRY glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data)
{
    ++g_attr_epoch;
    if(std::getenv("ZCAT_CALL_STATS")) { ++g_stat_subdata; g_stat_subbytes += (long long) size; }
    if(target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER && !buf_target_extra(target))
    {
        set_error(GL_INVALID_ENUM);
        return;
    }
    GLuint name = buf_id_of(target);
    auto it = g_ctx.buffers.find(name);
    if(offset < 0 || size < 0 || !data || it == g_ctx.buffers.end() ||
       (size_t) offset + (size_t) size > it->second.data.size())
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    if(size > 0) std::memcpy(it->second.data.data() + offset, data, (size_t) size);
}
GL_APICALL GLenum GL_APIENTRY glCheckFramebufferStatus(GLenum)
{
    if(!g_ctx.bound_framebuffer) return GL_FRAMEBUFFER_COMPLETE;
    auto it = g_ctx.framebuffers.find(g_ctx.bound_framebuffer);
    if(it == g_ctx.framebuffers.end()) return GL_FRAMEBUFFER_COMPLETE;
    const ZFramebuffer &f = it->second;
    if(f.width <= 0 || f.height <= 0) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
    if(!f.texture && !f.renderbuffer) return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
    return GL_FRAMEBUFFER_COMPLETE;
}
GL_APICALL void GL_APIENTRY glClear(GLbitfield mask)
{
    ensure_init();
    /* 鏂扮殑涓€甯у紑濮嬶細涓婁竴甯ц嫢娌¤蛋 glReadPixels锛坆lit/copy 璺緞锛変細鐣欎笅鍧楅槦鍒楋紝
     * 浣嗛偅鐢?8192 涓婇檺鍏滃簳锛屼笉鑳藉湪杩欓噷娓?鈥斺€?glClear 鏈夊彲鑳藉嚭鐜板湪 draw 涔嬪悗
     * 锛堥〉闈㈣嚜宸辩殑 clear 椤哄簭涓嶄繚璇侊級锛屼竴娓呭氨鎶婃湰甯х殑鍧楀叏涓簡銆?*/
    if(std::getenv("ZCAT_FRAME_STATS") && (mask & GL_COLOR_BUFFER_BIT) && (mask & GL_DEPTH_BUFFER_BIT))
    {
        static auto last = std::chrono::steady_clock::now();
        static int frame = 0;
        auto now = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        std::fprintf(stderr, "[zcat-frame] %d dt=%.1fms\n", ++frame, ms);
        stat_flush("frame");
    }
    if(std::getenv("ZCAT_PROFILE2"))
    {
        std::fprintf(stderr, "[zcat-prof2] draws=%lld tris=%lld tex=%.1fms lit=%.1fms pre=%.1fms draw=%.1fms px=%lld kept=%lld box=%lld iter=%lld cover=%lld blend=%lld resolve=%.1fms vs=%.1fms\n",
                     g_prof_draws, g_prof_tris, g_prof_tex_ms, g_prof_lit_ms, g_prof_pre_ms, g_prof_draw_ms,
                     g_prof_pixels, g_prof_passed, g_prof_box_px, g_prof_iter_px, g_stat_cover_px, g_stat_blend_px,
                     g_rs_resolve_ms, g_prof_vs_ms);
        g_rs_resolve_ms = 0.0;
        g_prof_vs_ms = 0.0;
        std::fprintf(stderr, "[zcat-prof2b] covrej=%lld iterations=%lld px=%lld\n",
                     g_prof_cov_rej, g_prof_iter_px, g_prof_pixels);
        g_prof_draws = 0; g_prof_tris = 0; g_prof_tex_ms = 0.0; g_prof_lit_ms = 0.0;
        g_prof_draw_ms = 0.0; g_prof_pre_ms = 0.0; g_prof_pixels = 0; g_prof_passed = 0; g_prof_box_px = 0;
        g_prof_iter_px = 0; g_stat_cover_px = 0; g_stat_blend_px = 0; g_prof_cov_rej = 0;
    }
    if(mask & ~(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT))
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    if(mask & GL_COLOR_BUFFER_BIT)
    {
        /* 鏂扮殑棰滆壊娓呴櫎鎰忓懗鐫€鏂扮殑涓€甯э細閲嶇疆鈥滆儗鏅簳鑹插彧閾轰竴娆♀€濈殑鏍囪銆?*/
        if(!g_ctx.bound_framebuffer) g_zdog_bg_done = false;
        flush();
        Target t = target();
        if(std::getenv("ZCAT_DEBUG_CLEAR"))
        {
            std::fprintf(stderr, "[clear] fb=%u size=%dx%d same_as_canvas=%d color=%.2f,%.2f,%.2f,%.2f\n",
                         g_ctx.bound_framebuffer, t.width, t.height,
                         (t.pixels && t.pixels == g_ctx.default_fb.pixels.data()) ? 1 : 0,
                         g_ctx.clear_color[0], g_ctx.clear_color[1],
                         g_ctx.clear_color[2], g_ctx.clear_color[3]);
        }
        if(!g_ctx.bound_framebuffer && t.pixels)
        {
            size_t cn = (size_t) t.width * (size_t) t.height;
            if(g_ctx.cov_acc.size() != cn) g_ctx.cov_acc.assign(cn, 0);
            else std::fill(g_ctx.cov_acc.begin(), g_ctx.cov_acc.end(), 0);
        }
        /* Zdog 妯″紡锛氶粯璁ゅ抚缂撳啿鐨勫簳鑹茬敤 clear color 娲剧敓鐨勭珫鍚戞笎鍙橈紝
         * 涓婃繁涓嬫祬锛屾浛鎺変竴鏁寸墖姝诲钩鑹诧紱绂诲睆 FBO锛堝弽灏?鎶樺皠锛変繚鎸佺函鑹叉竻闄ゃ€?*/
        /* Scissor is enabled: clear only the scissor rect, honoring the color mask. */
        if(g_ctx.scissor_test && t.pixels)
        {
            const int sx = g_ctx.scissor_box[0], sy = g_ctx.scissor_box[1];
            const int rx0 = std::max(0, sx), rx1 = std::min(t.width - 1, sx + g_ctx.scissor_box[2] - 1);
            const int ry0 = std::max(0, t.height - (sy + g_ctx.scissor_box[3]));
            const int ry1 = std::min(t.height - 1, t.height - sy - 1);
            unsigned char cr[4] = {
                (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[0] * 255.0f)),
                (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[1] * 255.0f)),
                (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[2] * 255.0f)),
                (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[3] * 255.0f))};
            const bool allm = g_ctx.color_mask[0] && g_ctx.color_mask[1] &&
                              g_ctx.color_mask[2] && g_ctx.color_mask[3];
            const uint32_t fill = t.pack(cr[0], cr[1], cr[2], cr[3]);
            for(int py = ry0; py <= ry1 && rx1 >= rx0; ++py)
            {
                uint32_t *row = t.pixels + (size_t) py * (size_t) t.width;
                if(allm) { for(int px = rx0; px <= rx1; ++px) row[px] = fill; continue; }
                for(int px = rx0; px <= rx1; ++px)
                {
                    unsigned char d[4];
                    t.unpack(row[px], &d[0], &d[1], &d[2], &d[3]);
                    for(int ch = 0; ch < 4; ++ch) if(g_ctx.color_mask[ch]) d[ch] = cr[ch];
                    row[px] = t.pack(d[0], d[1], d[2], d[3]);
                }
            }
        }
        else if(zdog_mode() && !g_ctx.bound_framebuffer && t.pixels &&
           g_ctx.color_mask[0] && g_ctx.color_mask[1] && g_ctx.color_mask[2])
        {
            zdog_fill_vgradient(t, g_ctx.clear_color);
        }
        else
        if(t.pixels)
        {
            bool all = g_ctx.color_mask[0] && g_ctx.color_mask[1] && g_ctx.color_mask[2] && g_ctx.color_mask[3];
            if(all)
            {
                g_ctx.painter.clear(t, g_ctx.clear_color);
            }
            else
            {
                /* 鍙啓浜嗛儴鍒嗛€氶亾锛坅quarium 姣忓抚鏈熬鍙斁 alpha 閫氶亾鍋氫竴娆″叏灞忔竻灞忥級銆?
                 * 鏃у啓娉曢€愬儚绱?unpack 鍐?pack锛屽洓涓€氶亾鍚勫仛涓€閬嶄綅绉?鎺╃爜锛岀瓑浜庢妸涓€涓?
                 * 绾綅鎿嶄綔鍙樻垚浜?100 涓囨瀛楃涓茬骇鎷嗚銆傝繖閲屾妸鈥滃摢浜涢€氶亾琚啓浜嗏€濋缂栬瘧
                 * 鎴愪竴瀵?and/or 鎺╃爜锛屽惊鐜噷鍙墿涓€娆℃寜浣嶄笌鎴栥€?*/
                const unsigned char cch[4] = {
                    (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[0] * 255.0f)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[1] * 255.0f)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[2] * 255.0f)),
                    (unsigned char) std::max(0.0f, std::min(255.0f, g_ctx.clear_color[3] * 255.0f))};
                const int      sh[4]      = {t.rshift, t.gshift, t.bshift, t.ashift};
                uint32_t       keep_mask  = 0xFFFFFFFFu;
                uint32_t       set_bits   = 0u;
                for(int ch = 0; ch < 4; ++ch)
                {
                    if(!g_ctx.color_mask[ch]) continue;
                    keep_mask &= ~(0xFFu << sh[ch]);
                    set_bits  |= ((uint32_t) cch[ch]) << sh[ch];
                }
                size_t n = (size_t) t.width * (size_t) t.height;
                if(keep_mask == 0u)
                {
                    std::fill(t.pixels, t.pixels + n, set_bits);
                }
                else
                {
                    uint32_t *px = t.pixels;
                    for(size_t i = 0; i < n; ++i) px[i] = (px[i] & keep_mask) | set_bits;
                }
            }
        }
        if(std::getenv("ZCAT_DEBUG_CUBE"))
            std::fprintf(stderr, "[cube-clear] fb=%u t=%dx%d px0=%08x mid=%08x color=%.2f,%.2f,%.2f,%.2f\n",
                         g_ctx.bound_framebuffer, t.width, t.height,
                         t.pixels ? (unsigned) t.pixels[0] : 0u,
                         (t.pixels && t.width > 0 && t.height > 0)
                             ? (unsigned) t.pixels[(size_t) (t.height / 2) * t.width + t.width / 2] : 0u,
                         g_ctx.clear_color[0], g_ctx.clear_color[1], g_ctx.clear_color[2],
                         g_ctx.clear_color[3]);
    }
    if(mask & GL_DEPTH_BUFFER_BIT)
    {
        flush();
        Target t = target();
        g_ctx.painter.reset_depth(t);
        g_ctx.lit_depth.assign((size_t) std::max(0, t.width) * (size_t) std::max(0, t.height), 0xffffu); g_hiz_dirty = true;
    }

    /* 闈欐€佸眰鐨勫抚棣栧喅绛栨斁鍦?draw_primitive 鐨勭涓€绗?draw 涓婏紝涓嶆斁杩欓噷锛?
     * glClear 姣忓抚浣滅敤鐨勬槸鍙︿竴鍧?target锛堣緭鍑洪潰锛夛紝涓?draw 鎵€鍦ㄧ殑绂诲睆闈笉鍚岋紝
     * 鎸傚湪杩欏効姘歌繙绛変笉鍒版椂鏈恒€?*/
}
GL_APICALL void GL_APIENTRY glClearColor(GLfloat r, GLfloat gg, GLfloat b, GLfloat a)
{
    auto clamp = [](GLfloat v) { return std::isfinite(v) ? std::min(1.0f, std::max(0.0f, v)) : 0.0f; };
    g_ctx.clear_color[0] = clamp(r);
    g_ctx.clear_color[1] = clamp(gg);
    g_ctx.clear_color[2] = clamp(b);
    g_ctx.clear_color[3] = clamp(a);
}
GL_APICALL void GL_APIENTRY glClearDepthf(GLfloat d) { g_ctx.clear_depth = std::isfinite(d) ? std::min(1.0f, std::max(0.0f, d)) : 1.0f; }
GL_APICALL void GL_APIENTRY glClearStencil(GLint) {}
GL_APICALL void GL_APIENTRY glColorMask(GLboolean r, GLboolean gg, GLboolean b, GLboolean a)
{
    g_ctx.color_mask[0] = r;
    g_ctx.color_mask[1] = gg;
    g_ctx.color_mask[2] = b;
    g_ctx.color_mask[3] = a;
}
GL_APICALL void GL_APIENTRY glCullFace(GLenum) { g_ctx.cull_face = true; }
GL_APICALL void GL_APIENTRY glFrontFace(GLenum mode)
{
    if(mode != GL_CCW && mode != GL_CW) { set_error(GL_INVALID_ENUM); return; }
    g_ctx.front_face = mode;
}
GL_APICALL void GL_APIENTRY glDepthFunc(GLenum func) { g_ctx.depth_func = func; if(!painter_mode()) g_ctx.depth_test = true; }
GL_APICALL void GL_APIENTRY glDepthMask(GLboolean flag) { g_ctx.depth_mask = flag != GL_FALSE; }
GL_APICALL void GL_APIENTRY glDisable(GLenum cap)
{
    if(cap == GL_DEPTH_TEST) g_ctx.depth_test = false;
    else if(cap == GL_BLEND) g_ctx.blend = false;
    else if(cap == GL_CULL_FACE) g_ctx.cull_face = false;
    else if(cap == GL_SCISSOR_TEST) g_ctx.scissor_test = false;
    else if(cap == GL_STENCIL_TEST) g_ctx.stencil_test = false;
    else if(cap == GL_RASTERIZER_DISCARD) g_ctx.rasterizer_discard = false;
    else if(cap == GL_DITHER || cap == GL_SAMPLE_COVERAGE || cap == GL_POLYGON_OFFSET_FILL ||
            cap == GL_SAMPLE_ALPHA_TO_COVERAGE) { /* fixed-function state: approximate no-op */ }
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glEnable(GLenum cap)
{
    if(cap == GL_DEPTH_TEST) { if(!painter_mode()) g_ctx.depth_test = true; }
    else if(cap == GL_BLEND) g_ctx.blend = true;
    else if(cap == GL_CULL_FACE) g_ctx.cull_face = true;
    else if(cap == GL_SCISSOR_TEST) g_ctx.scissor_test = true;
    else if(cap == GL_STENCIL_TEST) g_ctx.stencil_test = true;
    else if(cap == GL_RASTERIZER_DISCARD) g_ctx.rasterizer_discard = true;
    else if(cap == GL_DITHER || cap == GL_SAMPLE_COVERAGE || cap == GL_POLYGON_OFFSET_FILL ||
            cap == GL_SAMPLE_ALPHA_TO_COVERAGE) { /* fixed-function state: approximate no-op */ }
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glDisableVertexAttribArray(GLuint index)
{
    if(index >= 16) { set_error(GL_INVALID_VALUE); return; }
    vao().attribs[index].enabled = false;
}
GL_APICALL void GL_APIENTRY glEnableVertexAttribArray(GLuint index)
{
    if(index >= 16) { set_error(GL_INVALID_VALUE); return; }
    vao().attribs[index].enabled = true;
    if(std::getenv("ZCAT_DEBUG_ATTR"))
        std::fprintf(stderr, "[zcat-enable] index=%u vao=%u\n", index, g_ctx.current_vao);
}
GL_APICALL void GL_APIENTRY glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer)
{
    ++g_attr_epoch;
    if(index >= 16 || size < 1 || size > 4 || stride < 0)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    ZAttrib &a = vao().attribs[index];
    if(std::getenv("ZCAT_DEBUG_ATTR"))
        std::fprintf(stderr, "[zcat-vap] index=%u size=%d type=0x%x stride=%d ptr=%p buf=%u vao=%u\n",
                     index, size, (unsigned) type, stride, pointer, g_ctx.bound_array_buffer, g_ctx.current_vao);
    a.buffer = g_ctx.bound_array_buffer;
    a.size = size;
    a.type = type;
    a.normalized = normalized;
    a.stride = stride;
    a.pointer = pointer;
    a.enabled = true;
}
GL_APICALL void GL_APIENTRY glVertexAttribDivisor(GLuint index, GLuint divisor) { if(index >= 16) { set_error(GL_INVALID_VALUE); return; } ++g_attr_epoch; vao().attribs[index].divisor = divisor; }
GL_APICALL void GL_APIENTRY glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    if(std::getenv("ZCAT_CALL_STATS")) { ++g_stat_drawc; g_stat_idxc += (long long) count; }
    if(first < 0 || count < 0)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    std::vector<GLuint> indices((size_t) count);
    for(size_t i = 0; i < indices.size(); ++i) indices[i] = (GLuint) (first + (GLint) i);
    g_zdog_object_seed = ++g_zdog_draw_seq;
    draw_primitive(mode, indices, false);
}
GL_APICALL void GL_APIENTRY glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    if(std::getenv("ZCAT_NO_DRAW")) return;
    ZStatTimer stat_t;
    if(std::getenv("ZCAT_CALL_STATS")) { ++g_stat_drawc; g_stat_idxc += (long long) count; }
    auto bit = g_ctx.buffers.find(g_ctx.bound_element_buffer);
    if(bit == g_ctx.buffers.end()) return;
    size_t esize = type == GL_UNSIGNED_BYTE ? 1 : type == GL_UNSIGNED_SHORT ? 2 : 4;
    size_t off = (size_t) (uintptr_t) indices;
    std::vector<GLuint> idx((size_t) std::max(0, count));
    for(size_t i = 0; i < idx.size(); ++i)
    {
        size_t p = off + i * esize;
        if(p + esize > bit->second.data.size()) return;
        if(esize == 1) idx[i] = bit->second.data[p];
        else if(esize == 2) { unsigned short v; std::memcpy(&v, bit->second.data.data() + p, 2); idx[i] = v; }
        else { unsigned int v; std::memcpy(&v, bit->second.data.data() + p, 4); idx[i] = v; }
    }
    g_zdog_object_seed = ++g_zdog_draw_seq;
    draw_primitive(mode, idx, true);
}
GL_APICALL void GL_APIENTRY glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instancecount)
{
    if(instancecount <= 1) { glDrawArrays(mode, first, count); return; }
    g_ctx.instance_count = instancecount;
    for(GLsizei i = 0; i < instancecount; ++i)
    {
        g_inst_current = i;
        glDrawArrays(mode, first, count);
    }
    g_inst_current = 0;
    g_ctx.instance_count = 0;
}
GL_APICALL void GL_APIENTRY glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instancecount)
{
    if(std::getenv("ZCAT_DEBUG_INST"))
    {
        static int s_calls = 0;
        if(s_calls++ < 20)
            std::fprintf(stderr, "[es-inst] call#%d mode=%u count=%d type=%u inst=%d\n",
                         s_calls, (unsigned) mode, (int) count, (unsigned) type, (int) instancecount);
    }
    if(instancecount <= 1) { glDrawElements(mode, count, type, indices); return; }
    g_ctx.instance_count = instancecount;
    for(GLsizei i = 0; i < instancecount; ++i)
    {
        g_inst_current = i;
        glDrawElements(mode, count, type, indices);
    }
    g_inst_current = 0;
    g_ctx.instance_count = 0;
}
GL_APICALL void GL_APIENTRY glFinish(void) { flush(); }
GL_APICALL void GL_APIENTRY glFlush(void) { flush(); }
GL_APICALL void GL_APIENTRY glViewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
    if(w < 0 || h < 0)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    /* 页面习惯用 DOM canvas.width/height 设 viewport，而宿主按像素预算把 drawingBuffer
     * 缩过了（见 webgl_create）。不夹的话绘制会被裁到左上角，画面只剩四分之一。 */
    if(!g_ctx.bound_framebuffer)
    {
        if(w > (GLsizei) g_ctx.width) w = (GLsizei) g_ctx.width;
        if(h > (GLsizei) g_ctx.height) h = (GLsizei) g_ctx.height;
        if(x < 0) x = 0;
        if(y < 0) y = 0;
    }
    g_ctx.viewport[0]=x; g_ctx.viewport[1]=y; g_ctx.viewport[2]=w; g_ctx.viewport[3]=h;
}
GL_APICALL void GL_APIENTRY glScissor(GLint x, GLint y, GLsizei width, GLsizei height)
{
    if(width < 0 || height < 0) { set_error(GL_INVALID_VALUE); return; }
    g_ctx.scissor_box[0] = (int) x;
    g_ctx.scissor_box[1] = (int) y;
    g_ctx.scissor_box[2] = (int) width;
    g_ctx.scissor_box[3] = (int) height;
    ++g_attr_epoch;
}

/* ---------------- 鐠у嫭绨€电钖?---------------- */

GL_APICALL void GL_APIENTRY glGenBuffers(GLsizei n, GLuint *buffers)
{
    if(n < 0) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i=0;i<n;++i) { buffers[i]=gen_id(); g_ctx.buffers[buffers[i]] = ZBuffer{}; }
}
GL_APICALL void GL_APIENTRY glDeleteBuffers(GLsizei n, const GLuint *buffers)
{
    ++g_attr_epoch;
    if(n < 0) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i=0;i<n;++i) { g_ctx.buffers.erase(buffers[i]); if(g_ctx.bound_array_buffer==buffers[i]) g_ctx.bound_array_buffer=0; if(g_ctx.bound_element_buffer==buffers[i]) g_ctx.bound_element_buffer=0; }
}
GL_APICALL GLboolean GL_APIENTRY glIsBuffer(GLuint b) { return g_ctx.buffers.count(b) ? GL_TRUE : GL_FALSE; }

GL_APICALL void GL_APIENTRY glGenTextures(GLsizei n, GLuint *textures)
{
    if(n < 0) { set_error(GL_INVALID_VALUE); return; }
    if(n == 0) return;
    if(!textures) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i=0;i<n;++i) { textures[i]=gen_id(); g_ctx.textures[textures[i]] = ZTexture{}; }
}
GL_APICALL void GL_APIENTRY glDeleteTextures(GLsizei n, const GLuint *textures)
{
    if(n < 0) { set_error(GL_INVALID_VALUE); return; }
    if(n > 0 && !textures) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i=0;i<n;++i)
    {
        g_ctx.textures.erase(textures[i]);
        for(int u=0;u<8;++u) if(g_ctx.bound_texture[u]==textures[i]) g_ctx.bound_texture[u]=0;
    }
}
GL_APICALL GLboolean GL_APIENTRY glIsTexture(GLuint t)
{
    if(t == 0) return GL_FALSE;
    auto it = g_ctx.textures.find(t);
    return (it != g_ctx.textures.end() && it->second.ever_bound) ? GL_TRUE : GL_FALSE;
}
GL_APICALL void GL_APIENTRY glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels)
{
    int face = -1;
    /* GL_TEXTURE_CUBE_MAP_POSITIVE_X .. NEGATIVE_Z = 0x8515 .. 0x851A */
    if(target >= 0x8515 && target <= 0x851A) face = (int) (target - 0x8515);
    else if(target != GL_TEXTURE_2D) { set_error(GL_INVALID_ENUM); return; }
    if(level < 0 || width < 0 || height < 0 || border != 0)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    if(level > 0) return;
    GLuint bound = (face >= 0) ? g_ctx.bound_cube[g_ctx.active_texture]
                              : g_ctx.bound_texture[g_ctx.active_texture];
    auto bit = g_ctx.textures.find(bound);
    if(bit == g_ctx.textures.end())
    {
        set_error(GL_INVALID_OPERATION);
        return;
    }
    ZTexture &t = bit->second;
    t.width = width; t.height = height;
    t.internal_format = (GLenum) internalformat;
    t.format = format; t.type = type;
    size_t need = (size_t) width * (size_t) height * 4;
    if(face >= 0)
    {
        t.is_cube = true;
        t.face_w[face] = width;
        t.face_h[face] = height;
        t.faces[face].assign(need, 0);
        if(std::getenv("ZCAT_DEBUG_CUBE"))
            std::fprintf(stderr, "[cube-face] face=%d %dx%d pixels=%p ok=%d\n",
                         face, width, height, pixels, pixels ? 1 : 0);
        if(pixels && need)
        {
            if(format == GL_RGBA && type == GL_UNSIGNED_BYTE)
                std::memcpy(t.faces[face].data(), pixels, need);
            else
                std::memset(t.faces[face].data(), 0, need);
        }
        return;
    }
    t.data.assign(need, 0);
    if(pixels && need)
    {
        // The approximate backend stores RGBA8; accept the common unsized/sized RGBA path.
        if(format == GL_RGBA && type == GL_UNSIGNED_BYTE)
            std::memcpy(t.data.data(), pixels, need);
        else
            std::memset(t.data.data(), 0, need);
    }
    if(std::getenv("ZCAT_DEBUG_TEXUP"))
    {
        size_t mid = t.data.empty() ? 0 : ((size_t) (height / 2) * (size_t) width +
                                           (size_t) (width / 2)) * 4;
        std::fprintf(stderr, "[texup] id=%u %dx%d px0=%d,%d,%d,%d mid=%d,%d,%d,%d\n", bound, width,
                     height, t.data.empty() ? -1 : (int) t.data[0],
                     t.data.empty() ? -1 : (int) t.data[1],
                     t.data.empty() ? -1 : (int) t.data[2],
                     t.data.empty() ? -1 : (int) t.data[3],
                     (mid && mid + 3 < t.data.size()) ? (int) t.data[mid] : -1,
                     (mid && mid + 3 < t.data.size()) ? (int) t.data[mid + 1] : -1,
                     (mid && mid + 3 < t.data.size()) ? (int) t.data[mid + 2] : -1,
                     (mid && mid + 3 < t.data.size()) ? (int) t.data[mid + 3] : -1);
    }
}
GL_APICALL void GL_APIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels)
{
    if(target != GL_TEXTURE_2D) { set_error(GL_INVALID_ENUM); return; }
    if(level < 0 || xoffset < 0 || yoffset < 0 || width < 0 || height < 0)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    if(level > 0) return;
    if(width > 0 && height > 0 && !pixels) { set_error(GL_INVALID_VALUE); return; }
    auto bit = g_ctx.textures.find(g_ctx.bound_texture[g_ctx.active_texture]);
    if(bit == g_ctx.textures.end()) { set_error(GL_INVALID_OPERATION); return; }
    ZTexture &t = bit->second;
    if(xoffset + width > t.width || yoffset + height > t.height)
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    if(format != GL_RGBA || type != GL_UNSIGNED_BYTE) return;
    for(int y=0;y<height;++y)
    {
        int dy = yoffset + y;
        for(int x=0;x<width;++x)
        {
            int dx = xoffset + x;
            std::memcpy(t.data.data() + ((size_t)dy*t.width+dx)*4,
                        (const unsigned char*)pixels + ((size_t)y*width+x)*4, 4);
        }
    }
}
GL_APICALL void GL_APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param)
{
    bool cube = (target == GL_TEXTURE_CUBE_MAP || (target >= 0x8515 && target <= 0x851A));
    if(target != GL_TEXTURE_2D && !cube) { set_error(GL_INVALID_ENUM); return; }
    auto bit = g_ctx.textures.find(cube ? g_ctx.bound_cube[g_ctx.active_texture]
                                        : g_ctx.bound_texture[g_ctx.active_texture]);
    if(bit == g_ctx.textures.end()) { set_error(GL_INVALID_OPERATION); return; }
    ZTexture &t = bit->second;
    if(pname == GL_TEXTURE_MIN_FILTER)
    {
        if(param != GL_NEAREST && param != GL_LINEAR && param != GL_NEAREST_MIPMAP_NEAREST &&
           param != GL_LINEAR_MIPMAP_NEAREST && param != GL_NEAREST_MIPMAP_LINEAR &&
           param != GL_LINEAR_MIPMAP_LINEAR)
            set_error(GL_INVALID_ENUM);
        else t.min_filter = param;
    }
    else if(pname == GL_TEXTURE_MAG_FILTER)
    {
        if(param != GL_NEAREST && param != GL_LINEAR) set_error(GL_INVALID_ENUM);
        else t.mag_filter = param;
    }
    else if(pname == GL_TEXTURE_WRAP_S)
    {
        if(param != GL_CLAMP_TO_EDGE && param != GL_REPEAT && param != GL_MIRRORED_REPEAT)
            set_error(GL_INVALID_ENUM);
        else t.wrap_s = param;
    }
    else if(pname == GL_TEXTURE_WRAP_T)
    {
        if(param != GL_CLAMP_TO_EDGE && param != GL_REPEAT && param != GL_MIRRORED_REPEAT)
            set_error(GL_INVALID_ENUM);
        else t.wrap_t = param;
    }
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glTexParameteriv(GLenum target, GLenum pname, const GLint *params) { if(params) glTexParameteri(target, pname, params[0]); }
GL_APICALL void GL_APIENTRY glGetTexParameteriv(GLenum target, GLenum pname, GLint *params)
{
    if(!params) return;
    if(target != GL_TEXTURE_2D) { set_error(GL_INVALID_ENUM); return; }
    auto bit = g_ctx.textures.find(g_ctx.bound_texture[g_ctx.active_texture]);
    if(bit == g_ctx.textures.end()) { set_error(GL_INVALID_OPERATION); return; }
    ZTexture &t = bit->second;
    if(pname == GL_TEXTURE_MIN_FILTER) *params = t.min_filter;
    else if(pname == GL_TEXTURE_MAG_FILTER) *params = t.mag_filter;
    else if(pname == GL_TEXTURE_WRAP_S) *params = t.wrap_s;
    else if(pname == GL_TEXTURE_WRAP_T) *params = t.wrap_t;
    else set_error(GL_INVALID_ENUM);
}
static void get_tex_level_param(GLuint texture, GLint level, GLenum pname, GLint *params)
{
    if(!params) return;
    if(level < 0) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.textures.find(texture);
    if(it == g_ctx.textures.end()) { *params = 0; return; }
    const ZTexture &t = it->second;
    if(level > 0) { *params = 0; return; }
    switch(pname)
    {
    case GL_TEXTURE_WIDTH: *params = t.width; break;
    case GL_TEXTURE_HEIGHT: *params = t.height; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *params = (GLint) t.internal_format; break;
    case GL_TEXTURE_RED_SIZE:
    case GL_TEXTURE_GREEN_SIZE:
    case GL_TEXTURE_BLUE_SIZE:
    case GL_TEXTURE_ALPHA_SIZE: *params = 8; break;
    case GL_TEXTURE_DEPTH_SIZE:
    case GL_TEXTURE_STENCIL_SIZE: *params = 0; break;
    case GL_TEXTURE_RED_TYPE:
    case GL_TEXTURE_GREEN_TYPE:
    case GL_TEXTURE_BLUE_TYPE:
    case GL_TEXTURE_ALPHA_TYPE: *params = GL_UNSIGNED_BYTE; break;
    case GL_TEXTURE_COMPRESSED: *params = 0; break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glGetTexLevelParameteriv(GLenum target, GLint level, GLenum pname, GLint *params)
{
    if(target != GL_TEXTURE_2D) { set_error(GL_INVALID_ENUM); return; }
    get_tex_level_param(g_ctx.bound_texture[g_ctx.active_texture], level, pname, params);
}
GL_APICALL void GL_APIENTRY glGetTexLevelParameterfv(GLenum target, GLint level, GLenum pname, GLfloat *params)
{
    if(!params) return;
    GLint value = 0;
    glGetTexLevelParameteriv(target, level, pname, &value);
    *params = (GLfloat) value;
}
GL_APICALL void GL_APIENTRY glTexStorage2D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height)
{
    if(target != GL_TEXTURE_2D) { set_error(GL_INVALID_ENUM); return; }
    if(levels < 1 || width < 0 || height < 0) { set_error(GL_INVALID_VALUE); return; }
    glTexImage2D(target, 0, (GLint) internalformat, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}
GL_APICALL void GL_APIENTRY glGenerateMipmap(GLenum target)
{
    GLuint id = 0;
    if(target == GL_TEXTURE_2D) id = g_ctx.bound_texture[g_ctx.active_texture < 8 ? g_ctx.active_texture : 0];
    else if(target == GL_TEXTURE_CUBE_MAP) id = g_ctx.bound_cube[g_ctx.active_texture < 8 ? g_ctx.active_texture : 0];
    auto it = g_ctx.textures.find(id);
    if(it == g_ctx.textures.end()) return;
    ZTexture &t = it->second;
    if(target == GL_TEXTURE_CUBE_MAP)
    {
        /* ?????:????? */
        for(int f = 0; f < 6; ++f)
        {
            if(t.faces[f].empty() || t.face_w[f] <= 0 || t.face_h[f] <= 0) continue;
            std::vector<unsigned char> src = t.faces[f];
            int w = t.face_w[f], h = t.face_h[f];
            while(w > 1 || h > 1)
            {
                int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
                std::vector<unsigned char> dst((size_t) nw * (size_t) nh * 4, 0);
                for(int y = 0; y < nh; ++y)
                    for(int x = 0; x < nw; ++x)
                    {
                        int sx0 = x * 2, sy0 = y * 2;
                        int sx1 = std::min(w - 1, sx0 + 1), sy1 = std::min(h - 1, sy0 + 1);
                        for(int c = 0; c < 4; ++c)
                        {
                            int v = src[((size_t) sy0 * w + sx0) * 4 + c] + src[((size_t) sy0 * w + sx1) * 4 + c] +
                                    src[((size_t) sy1 * w + sx0) * 4 + c] + src[((size_t) sy1 * w + sx1) * 4 + c];
                            dst[((size_t) y * nw + x) * 4 + c] = (unsigned char) (v / 4);
                        }
                    }
                src.swap(dst);
                w = nw; h = nh;
            }
        }
        return;
    }
    if(t.data.empty() || t.width <= 0 || t.height <= 0) return;
    t.mips.clear();
    std::vector<unsigned char> src = t.data;
    int w = t.width, h = t.height;
    while(w > 1 || h > 1)
    {
        int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        ZTexture::ZMip lv;
        lv.w = nw; lv.h = nh;
        lv.data.assign((size_t) nw * (size_t) nh * 4, 0);
        for(int y = 0; y < nh; ++y)
            for(int x = 0; x < nw; ++x)
            {
                int sx0 = x * 2, sy0 = y * 2;
                int sx1 = std::min(w - 1, sx0 + 1), sy1 = std::min(h - 1, sy0 + 1);
                for(int c = 0; c < 4; ++c)
                {
                    int v = src[((size_t) sy0 * w + sx0) * 4 + c] + src[((size_t) sy0 * w + sx1) * 4 + c] +
                            src[((size_t) sy1 * w + sx0) * 4 + c] + src[((size_t) sy1 * w + sx1) * 4 + c];
                    lv.data[((size_t) y * nw + x) * 4 + c] = (unsigned char) (v / 4);
                }
            }
        src.swap(lv.data);
        t.mips.push_back(lv);   /* data ????,???? */
        t.mips.back().data = src;
        w = nw; h = nh;
    }
}

GL_APICALL void GL_APIENTRY glGenFramebuffers(GLsizei n, GLuint *framebuffers) { for(GLsizei i=0;i<n;++i) framebuffers[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteFramebuffers(GLsizei n, const GLuint *framebuffers)
{
    for(GLsizei i=0;i<n;++i)
    {
        if(g_ctx.bound_framebuffer == framebuffers[i]) { flush(); g_ctx.bound_framebuffer = 0; }
        g_ctx.framebuffers.erase(framebuffers[i]);
    }
}
GL_APICALL GLboolean GL_APIENTRY glIsFramebuffer(GLuint f) { return g_ctx.framebuffers.count(f) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glFramebufferTexture2D(GLenum, GLenum attachment, GLenum textarget, GLuint texture, GLint)
{
    if(!g_ctx.bound_framebuffer) return;
    ZFramebuffer &f = g_ctx.framebuffers[g_ctx.bound_framebuffer];
    if(attachment == GL_COLOR_ATTACHMENT0)
    {
        f.texture = texture;
        /* dynamic-cubemap 鎶婂叚闈㈢殑娓叉煋缁撴灉鍚勮嚜鎸傚埌 CUBE_MAP_POSITIVE_X鈥EGATIVE_Z锛?
         * 浠ュ墠杩欓噷鎶?face 鍙傛暟涓㈡帀锛屽叚娆℃覆鏌撳叏鍐欒繘鍚屼竴浠?2D data锛屾渶鍚庨噰鏍峰叏鏄粦鐨勩€?*/
        f.texture_face = (textarget >= 0x8515 && textarget <= 0x851A)
                             ? (int) (textarget - 0x8515) : -1;
        auto it = g_ctx.textures.find(texture);
        if(it != g_ctx.textures.end() && it->second.width > 0)
        {
            f.width = it->second.width;
            f.height = it->second.height;
            f.fb.resize(f.width, f.height);
        }
    }
    else if(attachment == GL_DEPTH_ATTACHMENT) f.depth_texture = texture;
    if(f.width <= 0) { f.width = g_ctx.width; f.height = g_ctx.height; f.fb.resize(f.width, f.height); }
}
GL_APICALL void GL_APIENTRY glFramebufferRenderbuffer(GLenum, GLenum attachment, GLenum, GLuint renderbuffer)
{
    if(!g_ctx.bound_framebuffer) return;
    ZFramebuffer &f = g_ctx.framebuffers[g_ctx.bound_framebuffer];
    if(attachment == GL_COLOR_ATTACHMENT0)
    {
        f.renderbuffer = renderbuffer;
        auto it = g_ctx.renderbuffers.find(renderbuffer);
        if(it != g_ctx.renderbuffers.end() && it->second.width > 0)
        {
            f.width = it->second.width;
            f.height = it->second.height;
            f.fb.resize(f.width, f.height);
        }
    }
    else if(attachment == GL_DEPTH_ATTACHMENT) f.depth_renderbuffer = renderbuffer;
    if(f.width <= 0) { f.width = g_ctx.width; f.height = g_ctx.height; f.fb.resize(f.width, f.height); }
}
GL_APICALL void GL_APIENTRY glGetFramebufferAttachmentParameteriv(GLenum, GLenum attachment, GLenum pname, GLint *params)
{
    if(!params) return;
    *params = 0;
    auto it = g_ctx.framebuffers.find(g_ctx.bound_framebuffer);
    if(it == g_ctx.framebuffers.end()) return;
    if(pname == GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE)
        *params = attachment == GL_COLOR_ATTACHMENT0 && it->second.texture ? GL_TEXTURE
                : attachment == GL_DEPTH_ATTACHMENT && it->second.depth_texture ? GL_TEXTURE
                : attachment == GL_COLOR_ATTACHMENT0 && it->second.renderbuffer ? GL_RENDERBUFFER
                : attachment == GL_DEPTH_ATTACHMENT && it->second.depth_renderbuffer ? GL_RENDERBUFFER : GL_NONE;
    else if(pname == GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME)
        *params = attachment == GL_COLOR_ATTACHMENT0 ? (GLint)(it->second.texture ? it->second.texture : it->second.renderbuffer)
                : (GLint)(it->second.depth_texture ? it->second.depth_texture : it->second.depth_renderbuffer);
}

GL_APICALL void GL_APIENTRY glGenRenderbuffers(GLsizei n, GLuint *renderbuffers) { for(GLsizei i=0;i<n;++i) renderbuffers[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteRenderbuffers(GLsizei n, const GLuint *renderbuffers)
{
    for(GLsizei i=0;i<n;++i) { if(g_ctx.bound_renderbuffer==renderbuffers[i]) g_ctx.bound_renderbuffer=0; g_ctx.renderbuffers.erase(renderbuffers[i]); }
}
GL_APICALL GLboolean GL_APIENTRY glIsRenderbuffer(GLuint r) { return g_ctx.renderbuffers.count(r) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glRenderbufferStorage(GLenum, GLenum internalformat, GLsizei width, GLsizei height)
{
    ZRenderbuffer &r = g_ctx.renderbuffers[g_ctx.bound_renderbuffer];
    r.width = width; r.height = height; r.format = internalformat;
}
GL_APICALL void GL_APIENTRY glRenderbufferStorageMultisample(GLenum target, GLsizei, GLenum internalformat, GLsizei width, GLsizei height)
{
    glRenderbufferStorage(target, internalformat, width, height);
}
GL_APICALL void GL_APIENTRY glGetRenderbufferParameteriv(GLenum, GLenum pname, GLint *params)
{
    if(!params) return;
    ZRenderbuffer &r = g_ctx.renderbuffers[g_ctx.bound_renderbuffer];
    if(pname == GL_RENDERBUFFER_WIDTH) *params = r.width;
    else if(pname == GL_RENDERBUFFER_HEIGHT) *params = r.height;
    else if(pname == GL_RENDERBUFFER_INTERNAL_FORMAT) *params = (GLint) r.format;
    else *params = 0;
}

GL_APICALL void GL_APIENTRY glGenVertexArrays(GLsizei n, GLuint *arrays)
{
    if(n < 0) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i=0;i<n;++i) { arrays[i]=gen_id(); g_ctx.vaos[arrays[i]] = ZVao{}; }
}
GL_APICALL void GL_APIENTRY glDeleteVertexArrays(GLsizei n, const GLuint *arrays)
{
    if(n < 0) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i=0;i<n;++i) { g_ctx.vaos.erase(arrays[i]); if(g_ctx.current_vao==arrays[i]) g_ctx.current_vao=0; }
}
GL_APICALL void GL_APIENTRY glBindVertexArray(GLuint array)
{
    if(array != 0 && !g_ctx.vaos.count(array)) { set_error(GL_INVALID_OPERATION); return; }
    g_ctx.current_vao = array;
    g_ctx.bound_element_buffer = vao().element_buffer;
}
GL_APICALL GLboolean GL_APIENTRY glIsVertexArray(GLuint a) { return g_ctx.vaos.count(a) ? GL_TRUE : GL_FALSE; }

/* ---------------- 閻偓閼规彃娅?缁嬪绨?---------------- */

GL_APICALL GLuint GL_APIENTRY glCreateShader(GLenum type)
{
    if(!valid_shader_type(type)) { set_error(GL_INVALID_ENUM); return 0; }
    GLuint id=gen_id();
    g_ctx.shaders[id].type=type;
    return id;
}
GL_APICALL void GL_APIENTRY glDeleteShader(GLuint shader)
{
    if(shader == 0) return;
    auto it = g_ctx.shaders.find(shader);
    if(it == g_ctx.shaders.end()) { set_error(GL_INVALID_VALUE); return; }
    /* 琚?program 寮曠敤鐨?shader 涓嶈兘绔嬪埢閿€姣侊細tdl 甯歌 delete-then-link 椤哄簭銆?*/
    bool attached = false;
    for(const auto &p : g_ctx.programs)
        for(auto s : p.second.shaders)
            if(s == shader) { attached = true; break; }
    if(!attached) g_ctx.shaders.erase(it);
}
GL_APICALL GLboolean GL_APIENTRY glIsShader(GLuint s) { return g_ctx.shaders.count(s) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glShaderSource(GLuint shader, GLsizei count, const GLchar *const*string, const GLint *length)
{
    if(count < 0) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.shaders.find(shader);
    if(it == g_ctx.shaders.end() || !string) { set_error(GL_INVALID_VALUE); return; }
    it->second.source.clear();
    it->second.compiled = false;
    for(GLsizei i=0;i<count;++i)
    {
        if(!string[i]) continue;
        if(length && length[i] >= 0) it->second.source.append(string[i], (size_t) length[i]);
        else it->second.source.append(string[i]);
    }
}
GL_APICALL void GL_APIENTRY glCompileShader(GLuint shader)
{
    auto it = g_ctx.shaders.find(shader);
    if(it == g_ctx.shaders.end())
    {
        set_error(GL_INVALID_VALUE);
        return;
    }
    it->second.compiled = shader_source_valid(it->second);
}
GL_APICALL void GL_APIENTRY glGetShaderiv(GLuint shader, GLenum pname, GLint *params)
{
    if(!params) return;
    auto it = g_ctx.shaders.find(shader);
    if(it == g_ctx.shaders.end()) { set_error(GL_INVALID_VALUE); return; }
    if(pname == GL_COMPILE_STATUS) *params = it->second.compiled ? 1 : 0;
    else if(pname == GL_SHADER_TYPE) *params = (GLint) it->second.type;
    else if(pname == GL_SHADER_SOURCE_LENGTH) *params = (GLint) it->second.source.size() + 1;
    else if(pname == GL_INFO_LOG_LENGTH) *params = 1;
    else if(pname == GL_DELETE_STATUS) *params = 0;
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *infoLog)
{
    if(bufSize < 0) { set_error(GL_INVALID_VALUE); return; }
    if(!g_ctx.shaders.count(shader)) { set_error(GL_INVALID_VALUE); return; }
    set_info_log(infoLog, bufSize, length, g_ctx.shaders[shader].compiled ? "" : "ZCat GLES approximate shader compile error");
}
GL_APICALL void GL_APIENTRY glGetShaderSource(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *source)
{
    if(bufSize < 0) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.shaders.find(shader);
    if(it == g_ctx.shaders.end()) { set_error(GL_INVALID_VALUE); set_info_log(source, bufSize, length, ""); return; }
    set_info_log(source, bufSize, length, it->second.source.c_str());
}

GL_APICALL GLuint GL_APIENTRY glCreateProgram(void) { GLuint id=gen_id(); g_ctx.programs[id] = ZProgram{}; return id; }
GL_APICALL void GL_APIENTRY glDeleteProgram(GLuint program)
{
    if(program == 0) return;
    if(!g_ctx.programs.count(program)) { set_error(GL_INVALID_VALUE); return; }
    g_ctx.programs.erase(program);
    if(g_ctx.current_program==program) g_ctx.current_program=0;
}
GL_APICALL GLboolean GL_APIENTRY glIsProgram(GLuint p) { return g_ctx.programs.count(p) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glAttachShader(GLuint program, GLuint shader)
{
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end() || !g_ctx.shaders.count(shader)) { set_error(GL_INVALID_VALUE); return; }
    if(std::find(it->second.shaders.begin(), it->second.shaders.end(), shader) != it->second.shaders.end())
    {
        set_error(GL_INVALID_OPERATION);
        return;
    }
    it->second.shaders.push_back(shader);
}
GL_APICALL void GL_APIENTRY glDetachShader(GLuint program, GLuint shader)
{
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    auto &v = it->second.shaders;
    v.erase(std::remove(v.begin(), v.end(), shader), v.end());
}
GL_APICALL void GL_APIENTRY glGetAttachedShaders(GLuint program, GLsizei maxCount, GLsizei *count, GLuint *shaders)
{
    if(maxCount < 0) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); if(count) *count = 0; return; }
    GLsizei n = 0;
    for(auto s : it->second.shaders) { if(n >= maxCount) break; if(shaders) shaders[n] = s; ++n; }
    if(count) *count = n;
}
GL_APICALL void GL_APIENTRY glBindAttribLocation(GLuint, GLuint, const GLchar *) {}
GL_APICALL GLint GL_APIENTRY glGetAttribLocation(GLuint program, const GLchar *name)
{
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return -1; }
    if(!it->second.linked) { set_error(GL_INVALID_OPERATION); return -1; }
    if(!name) return -1;
    std::string n(name);
    for(const auto &attrib : active_attribs(it->second))
        if(attrib.name == n) return attrib.location;
    return -1;
}
GL_APICALL GLint GL_APIENTRY glGetUniformLocation(GLuint program, const GLchar *name)
{
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) return -1;
    if(!it->second.linked) { set_error(GL_INVALID_OPERATION); return -1; }
    if(!name) return -1;
    std::string n(name);
    {
        size_t br = n.find('[');
        if(br != std::string::npos) n.resize(br);
    }
    for(const auto &u : it->second.uniforms)
        if(u.name == n) return u.location;
    return -1;
}
GL_APICALL void GL_APIENTRY glLinkProgram(GLuint program)
{
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    bool vs=false, fs=false;
    for(auto s : it->second.shaders)
    {
        auto sit = g_ctx.shaders.find(s);
        if(sit == g_ctx.shaders.end() || !sit->second.compiled) continue;
        if(sit->second.type == GL_VERTEX_SHADER) vs = true;
        if(sit->second.type == GL_FRAGMENT_SHADER)
        {
            fs = true;
            /* 源码在这里还活着，趁早把 out 变量名缓存下来 */
            it->second.frag_out = es3_scan_out_name(sit->second.source);
            float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            if(fragment_constant_color(sit->second, color))
                for(int i=0;i<4;++i) it->second.color[i] = color[i];
        }
    }
    it->second.linked = vs && fs;
    if(!it->second.linked && std::getenv("ZCAT_DEBUG_LINK"))
    {
        std::fprintf(stderr, "[zcat-link] program %u failed vs=%d fs=%d shaders=%zu\n",
                     program, (int) vs, (int) fs, it->second.shaders.size());
        for(auto s : it->second.shaders)
        {
            auto sit = g_ctx.shaders.find(s);
            if(sit == g_ctx.shaders.end()) continue;
            std::fprintf(stderr, "[zcat-link] shader %u type=%u compiled=%d src=%.120s\n",
                         s, sit->second.type, (int) sit->second.compiled,
                         sit->second.source.c_str());
        }
    }
    it->second.uniforms.clear();
    it->second.attribs.clear();
    it->second.attribs_cached = false;
    if(it->second.linked) it->second.uniforms = parse_uniforms(it->second);
    if(it->second.linked) active_attribs(it->second);
    it->second.green_to_blue = program_green_to_blue(it->second) ? 1 : 0;
    it->second.adds_two_textures = program_adds_two_textures(it->second) ? 1 : 0;
    it->second.blur9 = program_blur9(it->second) ? 1 : 0;
    /* 分类判定只在链接时做一次，draw 路径直接读缓存 */
    if(it->second.linked)
    {
        it->second.c_point_light = program_point_light(it->second) ? 1 : 0;
        it->second.c_tdl_lit = program_tdl_lit(it->second) ? 1 : 0;
        it->second.c_env_reflect = program_env_reflect(it->second) ? 1 : 0;
        it->second.c_shadow_write = program_shadow_write(it->second) ? 1 : 0;
        it->second.c_shadow_read = program_shadow_read(it->second) ? 1 : 0;
        /* Generic path: compile the real GLSL with the interpreter once per program. */
        {
            std::vector<mini_ele::GlslAttrDesc> ga;
            for(const ZActiveAttrib &a : it->second.attribs)
            {
                std::string tn = gl_type_name(a.type);
                if(tn.empty() || a.location < 0) continue;
                mini_ele::GlslAttrDesc d; d.name = a.name; d.type = tn; d.location = a.location;
                ga.push_back(d);
            }
            std::vector<mini_ele::GlslUniformDesc> gu;
            it->second.glsl_uni_off.clear();
            int gfloat = 0;
            for(const ZUniform &u : it->second.uniforms)
            {
                mini_ele::GlslUniformDesc d; d.name = u.name; d.type = gl_type_name(u.type); d.size = 1;
                int gn = gl_type_floats(u.type);
                if(gn > 0 && !d.type.empty())
                {
                    d.offset = gfloat;
                    d.size = u.size > 1 ? u.size : 1;
                    gfloat += gn * d.size;
                }
                else d.offset = -1;
                gu.push_back(d);
                it->second.glsl_uni_off.push_back(d.offset);
            }
            it->second.glsl_uni_floats = gfloat;
            std::string vsrc, fsrc;
            for(auto sid : it->second.shaders)
            {
                auto sit = g_ctx.shaders.find(sid);
                if(sit == g_ctx.shaders.end()) continue;
                if(sit->second.type == GL_VERTEX_SHADER) vsrc = sit->second.source;
                else if(sit->second.type == GL_FRAGMENT_SHADER) fsrc = sit->second.source;
            }
            std::vector<mini_ele::GlslVaryingDesc> gv;
            std::string ginfo;
            mini_ele::GlslProgram *gp = mini_ele::glsl_compile(
                mini_ele::glsl_es3_normalize(vsrc, true),
                mini_ele::glsl_es3_normalize(fsrc, false),
                ga, gu, &gv, &ginfo);
            if(it->second.glsl) mini_ele::glsl_free(it->second.glsl);
            it->second.glsl = gp;
            if(std::getenv("ZCAT_GENERIC_DEBUG"))
                std::fprintf(stderr, "[zcat-glsl] program %u %s vary=%zu floats=%d unis=%zu%s%s\n",
                             program, gp ? "ok" : "FAILED", gv.size(),
                             gp ? mini_ele::glsl_varying_floats(gp) : 0, gu.size(),
                             gp ? "" : " : ", gp ? "" : ginfo.c_str());
        }        /* ZCAT_DUMP_SHADERS=<dir>????????????????????? program ???????????????????????? glsl_eval_probe ??? */
        if(const char *dd = std::getenv("ZCAT_DUMP_SHADERS"))
        {
            static int s_dump_seq = 0;
            char base[600];
            const char *tag = std::getenv("ZCAT_DUMP_TAG") ? std::getenv("ZCAT_DUMP_TAG") : "p";
            std::snprintf(base, sizeof(base), "%s/%s%04u", dd, tag, (unsigned) s_dump_seq++);
                        for(auto sid : it->second.shaders)
            {
                auto sit = g_ctx.shaders.find(sid);
                if(sit == g_ctx.shaders.end()) continue;
                const char *sfx = (sit->second.type == GL_FRAGMENT_SHADER) ? "_fs.glsl" : "_vs.glsl";
                std::string path = std::string(base) + sfx;
                std::FILE *fp = std::fopen(path.c_str(), "wb");
                if(!fp) continue;
                std::fwrite(sit->second.source.data(), 1, sit->second.source.size(), fp);
                std::fclose(fp);
            }
std::fprintf(stderr, "[zcat-dump] %s\n", base);
        }
    }
}
GL_APICALL void GL_APIENTRY glUseProgram(GLuint program)
{
    if(program != 0)
    {
        auto it = g_ctx.programs.find(program);
        if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
        if(!it->second.linked) { set_error(GL_INVALID_OPERATION); return; }
    }
    g_ctx.current_program = program;
}
GL_APICALL void GL_APIENTRY glGetProgramiv(GLuint program, GLenum pname, GLint *params)
{
    if(!params) return;
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    if(pname == GL_LINK_STATUS) *params = it->second.linked ? 1 : 0;
    else if(pname == GL_ATTACHED_SHADERS) *params = (GLint) it->second.shaders.size();
    else if(pname == GL_ACTIVE_ATTRIBUTES) *params = (GLint) active_attribs(it->second).size();
    else if(pname == GL_ACTIVE_UNIFORMS) *params = (GLint) it->second.uniforms.size();
    else if(pname == GL_INFO_LOG_LENGTH) *params = 1;
    else if(pname == GL_DELETE_STATUS) *params = 0;
    else if(pname == GL_VALIDATE_STATUS) *params = it->second.linked ? 1 : 0;
    else if(pname == GL_PROGRAM_SEPARABLE) *params = it->second.separable ? 1 : 0;
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei *length, GLchar *infoLog)
{
    if(bufSize < 0) { set_error(GL_INVALID_VALUE); return; }
    if(!g_ctx.programs.count(program)) { set_error(GL_INVALID_VALUE); return; }
    set_info_log(infoLog, bufSize, length, g_ctx.programs[program].linked ? "" : "ZCat GLES approximate program link error");
}
GL_APICALL void GL_APIENTRY glGetActiveAttrib(GLuint program, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    if(bufSize < 0) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    auto attribs = active_attribs(it->second);
    if(index >= attribs.size()) { set_error(GL_INVALID_VALUE); return; }
    const ZActiveAttrib &a = attribs[index];
    if(size) *size = a.size;
    if(type) *type = a.type;
    set_info_log(name, bufSize, length, a.name.c_str());
}
GL_APICALL void GL_APIENTRY glGetActiveUniform(GLuint program, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    if(bufSize < 0) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.programs.find(program);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    if(index >= it->second.uniforms.size()) { set_error(GL_INVALID_VALUE); return; }
    const ZUniform &u = it->second.uniforms[index];
    if(size) *size = u.size;
    if(type) *type = u.type;
    set_info_log(name, bufSize, length, u.name.c_str());
}

/* ---------------- uniform ---------------- */

static ZUniform *uniform_at(GLint location)
{
    ZProgram *p = program();
    if(!p) { set_error(GL_INVALID_OPERATION); return nullptr; }
    if(location < 0) { set_error(GL_INVALID_OPERATION); return nullptr; }
    for(auto &u : p->uniforms) if(u.location == location) return &u;
    set_error(GL_INVALID_OPERATION);
    return nullptr;
}

GL_APICALL void GL_APIENTRY glUniform1i(GLint location, GLint v0)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = v0;
}
static void es3_store_fv(GLint location, int comps, GLsizei count, const float *v)
{
    ZUniform *u = uniform_at(location);
    if(!u || !v || count <= 0) return;
    if(u->size <= 1 || (int) u->elems.size() < comps * u->size)
    {
        for(int i = 0; i < comps && i < 4; ++i) u->f[i] = v[i];
        return;
    }
    size_t n = (size_t) count * (size_t) comps;
    if(n > u->elems.size()) n = u->elems.size();
    for(size_t i = 0; i < n; ++i) u->elems[i] = v[i];
}
static void es3_store_iv(GLint location, int comps, GLsizei count, const GLint *v)
{
    ZUniform *u = uniform_at(location);
    if(!u || !v || count <= 0) return;
    if(u->size <= 1 || (int) u->elems.size() < comps * u->size)
    {
        for(int i = 0; i < comps && i < 4; ++i) u->i[i] = v[i];
        return;
    }
    size_t n = (size_t) count * (size_t) comps;
    if(n > u->elems.size()) n = u->elems.size();
    for(size_t i = 0; i < n; ++i) u->elems[i] = (float) v[i];
}
GL_APICALL void GL_APIENTRY glUniform1f(GLint location, GLfloat v0)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->f[0] = v0;
}
GL_APICALL void GL_APIENTRY glUniform2f(GLint location, GLfloat v0, GLfloat v1)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->f[0] = v0; u->f[1] = v1;
}
GL_APICALL void GL_APIENTRY glUniform3f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->f[0] = v0; u->f[1] = v1; u->f[2] = v2;
}
GL_APICALL void GL_APIENTRY glUniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->f[0] = v0; u->f[1] = v1; u->f[2] = v2; u->f[3] = v3;
    if(u->name_color < 0)
    {
        std::string n = u->name;
        for(char &c : n) c = (char) std::tolower((unsigned char) c);
        u->name_color = (n.find("color") != std::string::npos ||
                         n.find("colour") != std::string::npos) ? 1 : 0;
    }
    if(u->name_color == 1)
    {
        ZProgram *p = program();
        if(p) { p->color[0]=v0; p->color[1]=v1; p->color[2]=v2; p->color[3]=v3; }
        return;
    }
    if(location == 0)
    {
        ZProgram *p = program();
        if(p) { p->color[0]=v0; p->color[1]=v1; p->color[2]=v2; p->color[3]=v3; }
    }
}
GL_APICALL void GL_APIENTRY glUniform4fv(GLint location, GLsizei count, const GLfloat *value)
{
    es3_store_fv(location, 4, count, value);
}
GL_APICALL void GL_APIENTRY glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value)
{
    if(std::getenv("ZCAT_CALL_STATS")) ++g_stat_uniformc;
    ZUniform *u = uniform_at(location);
    ZProgram *p = program();
    if(!u || !p || !value || count <= 0) return;
    if(u->type != GL_FLOAT_MAT4) return;
    if(transpose)
    {
        for(int r=0;r<4;++r) for(int c=0;c<4;++c) u->m[c*4+r] = value[r*4+c];
    }
    else std::memcpy(u->m, value, sizeof(float)*16);
    if(u->name == "mvp" || u->name == "matrix") std::memcpy(p->mvp, u->m, sizeof(float)*16);
}
GL_APICALL void GL_APIENTRY glGetUniformfv(GLuint program_id, GLint location, GLfloat *params)
{
    if(!params) return;
    if(location < 0) { set_error(GL_INVALID_OPERATION); return; }
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    for(const auto &u : it->second.uniforms)
        if(u.location == location) { for(int i=0;i<4;++i) params[i]=u.f[i]; return; }
    set_error(GL_INVALID_OPERATION);
}
GL_APICALL void GL_APIENTRY glGetUniformiv(GLuint program_id, GLint location, GLint *params)
{
    if(!params) return;
    if(location < 0) { set_error(GL_INVALID_OPERATION); return; }
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    for(const auto &u : it->second.uniforms)
        if(u.location == location) { for(int i=0;i<4;++i) params[i]=u.i[i]; return; }
    set_error(GL_INVALID_OPERATION);
}

/* ---------------- 閸嶅繒绀?閺屻儴顕?---------------- */

GL_APICALL GLenum GL_APIENTRY glGetError(void)
{
    GLenum e = g_ctx.last_error;
    g_ctx.last_error = GL_NO_ERROR;
    return e;
}
static const char *const k_extensions[] = {
    "GL_OES_texture_npot",
    "GL_OES_vertex_array_object",
    "GL_EXT_texture_filter_anisotropic",
    "GL_KHR_debug"
};
static const GLuint k_extension_count = (GLuint) (sizeof(k_extensions) / sizeof(k_extensions[0]));

GL_APICALL const GLubyte *GL_APIENTRY glGetString(GLenum name)
{
    if(name == GL_VENDOR) return (const GLubyte *) "ZCat";
    if(name == GL_RENDERER) return (const GLubyte *) "ZCat software GLES";
    if(name == GL_VERSION) return (const GLubyte *) "OpenGL ES 3.2 ZCat";
    if(name == GL_SHADING_LANGUAGE_VERSION) return (const GLubyte *) "OpenGL ES GLSL ES 3.20 ZCat";
    set_error(GL_INVALID_ENUM);
    return nullptr;
}
GL_APICALL const GLubyte *GL_APIENTRY glGetStringi(GLenum name, GLuint index)
{
    if(name != GL_EXTENSIONS) { set_error(GL_INVALID_ENUM); return nullptr; }
    if(index >= k_extension_count) { set_error(GL_INVALID_VALUE); return nullptr; }
    return (const GLubyte *) k_extensions[index];
}
GL_APICALL void GL_APIENTRY glGetIntegerv(GLenum pname, GLint *data)
{
    if(!data) return;
    if(pname == GL_VIEWPORT) { for(int i=0;i<4;++i) data[i]=g_ctx.viewport[i]; }
    else if(pname == GL_FRAMEBUFFER_BINDING) data[0]=(GLint)g_ctx.bound_framebuffer;
    else if(pname == GL_RENDERBUFFER_BINDING) data[0]=(GLint)g_ctx.bound_renderbuffer;
    else if(pname == GL_ARRAY_BUFFER_BINDING) data[0]=(GLint)g_ctx.bound_array_buffer;
    else if(pname == GL_ELEMENT_ARRAY_BUFFER_BINDING) data[0]=(GLint)g_ctx.bound_element_buffer;
    else if(pname == GL_CURRENT_PROGRAM) data[0]=(GLint)g_ctx.current_program;
    else if(pname == GL_VERTEX_ARRAY_BINDING) data[0]=(GLint)g_ctx.current_vao;
    else if(pname == GL_MAJOR_VERSION) data[0]=3;
    else if(pname == GL_MINOR_VERSION) data[0]=2;
    else if(pname == GL_MAX_VERTEX_ATTRIBS) data[0]=16;
    else if(pname == GL_MAX_VERTEX_ATTRIB_BINDINGS) data[0]=16;
    else if(pname == GL_MAX_VERTEX_ATTRIB_RELATIVE_OFFSET) data[0]=0x7fffffff;
    else if(pname == GL_NUM_EXTENSIONS) data[0]=(GLint)k_extension_count;
    else if(pname == GL_COLOR_WRITEMASK) { for(int i=0;i<4;++i) data[i] = g_ctx.color_mask[i] ? 1 : 0; }
    else if(pname == GL_DEPTH_WRITEMASK) data[0] = g_ctx.depth_mask ? 1 : 0;
    else if(pname == GL_DEPTH_FUNC) data[0] = (GLint) g_ctx.depth_func;
    else if(pname == GL_FRONT_FACE) data[0] = (GLint) g_ctx.front_face;
    else if(pname == GL_MAX_TEXTURE_SIZE || pname == GL_MAX_RENDERBUFFER_SIZE) data[0]=4096;
    /* MAX_CUBE_MAP_TEXTURE_SIZE(0x851C)锛歵dl 鐢ㄥ畠绠?clampToMaxSize锛?
     * 浠ュ墠钀藉埌 else 杩斿洖 0锛岀珛鏂逛綋璐村浘琚缉鎴?0脳0 鈫?鍏潰鍙湁 1脳1 鍗犱綅鑹诧紝
     * 澶╃┖鐩掓暣鍧楅粦锛坉ynamic-cubemap 灏辨槸杩欎箞琚潙鐨勶級銆?*/
    else if(pname == 0x851C) data[0]=4096;
    else if(pname == 0x8514) data[0]=(GLint)g_ctx.bound_cube[g_ctx.active_texture];
    else if(pname == GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS || pname == GL_MAX_TEXTURE_IMAGE_UNITS ||
            pname == GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS) data[0]=8;
    else if(pname == GL_MAX_VERTEX_UNIFORM_VECTORS || pname == GL_MAX_FRAGMENT_UNIFORM_VECTORS) data[0]=256;
    else if(pname == GL_MAX_VARYING_VECTORS) data[0]=16;
    else if(pname == GL_ACTIVE_TEXTURE) data[0]=(GLint)(GL_TEXTURE0 + g_ctx.active_texture);
    else if(pname == GL_TEXTURE_BINDING_2D) data[0]=(GLint)g_ctx.bound_texture[g_ctx.active_texture];
    else if(pname == GL_PACK_ALIGNMENT || pname == GL_UNPACK_ALIGNMENT) data[0]=4;
    else if(pname == GL_SCISSOR_BOX) { data[0]=g_ctx.scissor_box[0]; data[1]=g_ctx.scissor_box[1]; data[2]=g_ctx.scissor_box[2]; data[3]=g_ctx.scissor_box[3]; }
    else if(pname == GL_MAX_3D_TEXTURE_SIZE) data[0]=2048;
    else if(pname == GL_MAX_ARRAY_TEXTURE_LAYERS) data[0]=2048;
    else if(pname == GL_MAX_DRAW_BUFFERS) data[0]=1;
    else if(pname == GL_MAX_COLOR_ATTACHMENTS) data[0]=1;
    else if(pname == GL_MAX_SAMPLES) data[0]=0;
    else if(pname == GL_MAX_UNIFORM_BUFFER_BINDINGS) data[0]=64;
    else if(pname == GL_MAX_UNIFORM_BLOCK_SIZE) data[0]=16384;
    else if(pname == GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS || pname == GL_MAX_TEXTURE_IMAGE_UNITS) data[0]=8;
    else if(pname == GL_UNIFORM_BUFFER_BINDING) data[0]=(GLint)buf_id_of(GL_UNIFORM_BUFFER);
    else if(pname == GL_PIXEL_PACK_BUFFER_BINDING) data[0]=(GLint)buf_id_of(GL_PIXEL_PACK_BUFFER);
    else if(pname == GL_PIXEL_UNPACK_BUFFER_BINDING) data[0]=(GLint)buf_id_of(GL_PIXEL_UNPACK_BUFFER);
    else if(pname == GL_COPY_READ_BUFFER_BINDING) data[0]=(GLint)buf_id_of(GL_COPY_READ_BUFFER);
    else if(pname == GL_COPY_WRITE_BUFFER_BINDING) data[0]=(GLint)buf_id_of(GL_COPY_WRITE_BUFFER);
    else if(pname == GL_TRANSFORM_FEEDBACK_BUFFER_BINDING) data[0]=0;
    else if(pname == GL_TEXTURE_BINDING_3D) data[0]=(GLint)g_ctx.bound_texture[g_ctx.active_texture];
    else if(pname == GL_TEXTURE_BINDING_CUBE_MAP) data[0]=(GLint)g_ctx.bound_cube[g_ctx.active_texture];
    else { data[0]=0; set_error(GL_INVALID_ENUM); }
}
GL_APICALL void GL_APIENTRY glGetFloatv(GLenum pname, GLfloat *data)
{
    if(!data) return;
    if(pname == GL_COLOR_CLEAR_VALUE) { for(int i=0;i<4;++i) data[i]=g_ctx.clear_color[i]; }
    else if(pname == GL_DEPTH_CLEAR_VALUE) data[0]=g_ctx.clear_depth;
    else if(pname == GL_LINE_WIDTH) data[0]=1.0f;
    else if(pname == GL_DEPTH_RANGE) { data[0]=0.0f; data[1]=1.0f; }
    else { data[0]=0.0f; set_error(GL_INVALID_ENUM); }
}
GL_APICALL void GL_APIENTRY glGetBooleanv(GLenum pname, GLboolean *data)
{
    if(!data) return;
    if(pname == GL_COLOR_WRITEMASK) { for(int i=0;i<4;++i) data[i] = g_ctx.color_mask[i]; return; }
    if(pname == GL_DEPTH_WRITEMASK) { data[0] = g_ctx.depth_mask ? GL_TRUE : GL_FALSE; return; }
    if(pname == GL_BLEND) { data[0] = g_ctx.blend ? GL_TRUE : GL_FALSE; return; }
    if(pname == GL_CULL_FACE) { data[0] = g_ctx.cull_face ? GL_TRUE : GL_FALSE; return; }
    if(pname == GL_DEPTH_TEST) { data[0] = g_ctx.depth_test ? GL_TRUE : GL_FALSE; return; }
    if(pname == GL_SCISSOR_TEST) { data[0] = g_ctx.scissor_test ? GL_TRUE : GL_FALSE; return; }
    if(pname == GL_STENCIL_TEST) { data[0] = g_ctx.stencil_test ? GL_TRUE : GL_FALSE; return; }
    GLint v[4] = {0, 0, 0, 0};
    glGetIntegerv(pname, v);
    data[0] = v[0] ? GL_TRUE : GL_FALSE;
}
GL_APICALL void GL_APIENTRY glGetBufferParameteriv(GLenum target, GLenum pname, GLint *params)
{
    if(!params) return;
    GLuint name = 0;
    if(target == GL_ARRAY_BUFFER) name = g_ctx.bound_array_buffer;
    else if(target == GL_ELEMENT_ARRAY_BUFFER) name = g_ctx.bound_element_buffer;
    else { set_error(GL_INVALID_ENUM); return; }
    auto it = g_ctx.buffers.find(name);
    if(pname == GL_BUFFER_SIZE) { *params = it == g_ctx.buffers.end() ? 0 : (GLint) it->second.data.size(); return; }
    if(pname == GL_BUFFER_USAGE) { *params = it == g_ctx.buffers.end() ? GL_STATIC_DRAW : (GLint) it->second.usage; return; }
    set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetVertexAttribiv(GLuint index, GLenum pname, GLint *params)
{
    if(!params) return;
    if(index >= 16) { set_error(GL_INVALID_VALUE); return; }
    ZAttrib attrib;
    auto it = vao().attribs.find(index);
    if(it != vao().attribs.end()) attrib = it->second;
    if(pname == GL_VERTEX_ATTRIB_ARRAY_SIZE) *params = attrib.size;
    else if(pname == GL_VERTEX_ATTRIB_ARRAY_STRIDE) *params = attrib.stride;
    else if(pname == GL_VERTEX_ATTRIB_ARRAY_TYPE) *params = (GLint) attrib.type;
    else if(pname == GL_VERTEX_ATTRIB_ARRAY_NORMALIZED) *params = attrib.normalized ? 1 : 0;
    else if(pname == GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING) *params = (GLint) attrib.buffer;
    else if(pname == GL_VERTEX_ATTRIB_ARRAY_ENABLED) *params = attrib.enabled ? 1 : 0;
    else if(pname == GL_VERTEX_ATTRIB_ARRAY_DIVISOR) *params = (GLint) attrib.divisor;
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetVertexAttribPointerv(GLuint index, GLenum pname, void **pointer)
{
    if(!pointer) return;
    if(index >= 16) { set_error(GL_INVALID_VALUE); return; }
    if(pname != GL_VERTEX_ATTRIB_ARRAY_POINTER) { set_error(GL_INVALID_ENUM); return; }
    ZAttrib attrib;
    auto it = vao().attribs.find(index);
    if(it != vao().attribs.end()) attrib = it->second;
    *pointer = const_cast<void *>(attrib.pointer);
}
GL_APICALL GLboolean GL_APIENTRY glIsEnabled(GLenum cap)
{
    if(cap == GL_BLEND) return g_ctx.blend ? GL_TRUE : GL_FALSE;
    if(cap == GL_CULL_FACE) return g_ctx.cull_face ? GL_TRUE : GL_FALSE;
    if(cap == GL_DEPTH_TEST) return g_ctx.depth_test ? GL_TRUE : GL_FALSE;
    if(cap == GL_SCISSOR_TEST) return g_ctx.scissor_test ? GL_TRUE : GL_FALSE;
    if(cap == GL_STENCIL_TEST) return g_ctx.stencil_test ? GL_TRUE : GL_FALSE;
    if(cap == GL_RASTERIZER_DISCARD) return g_ctx.rasterizer_discard ? GL_TRUE : GL_FALSE;
    set_error(GL_INVALID_ENUM);
    return GL_FALSE;
}
GL_APICALL void GL_APIENTRY glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *pixels)
{
    if(!pixels || format != GL_RGBA || type != GL_UNSIGNED_BYTE) return;
    /* 鐢诲绠楁硶锛氳鍥炰箣鍓嶆妸杩欎竴甯ф敀涓嬬殑鍧楁寜娣卞害鎺掑ソ涓€娆″～瀹屻€傛斁鍦ㄨ繖閲屾槸鍥犱负
     * glReadPixels 鏄〉闈㈡嬁缁撴灉鐨勫敮涓€鍑哄彛锛坵ebgl_pixels 涔熻蛋瀹冿級锛?
     * 涔嬪墠鎵€鏈?draw 閮藉凡缁忓叆闃熴€佸嚑浣曚篃灏遍綈浜嗐€?*/
    zdog_flush_deferred();
    flush();
    Target t = target();
    if(!t.pixels) return;
    rscale_resolve(t);
    rscale_adapt();
    g_rs_draw_ms = 0.0;

    /* -------- 闈欐€佸眰锛氬抚鏈敹灏?--------
     * 閲嶅缓甯у彧钀戒簡闈欐€佸唴瀹癸紝杩欓噷鎶婂畠瀛樻垚搴曞浘锛涗负浜嗕笉璁╄繖涓€甯х己楸硷紝鍐嶆妸
     * 涓婁竴娆＄殑瀹屾暣鐢婚潰璐村洖鏄剧ず锛堣瑙変笂绛変簬閲嶅涓€甯э紝鏃犵紳锛夈€?
     * 甯歌甯у垯鎶婂綋鍓嶅畬鏁寸敾闈㈣涓嬫潵锛屼緵涓嬩竴娆￠噸寤哄抚璐村洖銆?*/
    if(static_mode() && !g_ctx.bound_framebuffer &&
       (int) t.width == g_static_w && (int) t.height == g_static_h)
    {
        size_t cn = (size_t) t.width * (size_t) t.height;
        if(g_static_pass)
        {
            if(g_static_px.size() == cn)
            {
                std::memcpy(g_static_px.data(), t.pixels, cn * sizeof(uint32_t));
                if(g_ctx.painter.zbuf_ref().size() == cn)
                    std::memcpy(g_static_zb.data(), g_ctx.painter.zbuf_ref().data(), cn * sizeof(unsigned short));
                if(g_ctx.lit_depth.size() == cn)
                    std::memcpy(g_static_lit.data(), g_ctx.lit_depth.data(), cn * sizeof(unsigned short));
                g_static_valid = true;
            }
            if(g_last_full_ok && g_last_full_px.size() == cn)
                std::memcpy(t.pixels, g_last_full_px.data(), cn * sizeof(uint32_t));
        }
        else if(g_last_full_px.size() == cn)
        {
            std::memcpy(g_last_full_px.data(), t.pixels, cn * sizeof(uint32_t));
            g_last_full_ok = true;
        }
    }

    if(std::getenv("ZCAT_DEBUG_STATIC"))
    {
        static int eof_n = 0;
        if(++eof_n % 20 == 0)
            std::fprintf(stderr, "[static-eof] frame=%d idx=%d g=%dx%d pass=%d valid=%d skip=%lld gframes=%d n0=%d\n",
                         g_static_frame, g_draw_idx, g_static_w, g_static_h, (int) g_static_pass, (int) g_static_valid,
                         g_static_skipped, g_static_frames,
                         g_dmark.size() > 0 ? g_dmark[0].n : -1);
    }

    /* 鏈抚缁撴潫锛氬抚璁℃暟銆佷笅涓€甯ц蛋甯歌杩樻槸閲嶅缓銆乨raw 搴忓彿锛岄兘鍦ㄨ繖涓敮涓€鍙潬鐨?
     * 甯ф湯鍑哄彛閲屽畾涓嬫潵锛坓lClear 鍜?glReadPixels 涓棿閭ｆ涓嶄繚璇佹瘡甯ч兘璧帮級銆?*/
    if(static_mode() && !g_ctx.bound_framebuffer)
    {
        ++g_static_frame;
        int period = g_static_valid ? static_period() : (static_min_streak() + 20);
        /* 涓€甯ч噷 glReadPixels 鍙兘琚皟澶氭锛堥〉闈㈢殑澶氫釜娓叉煋 pass锛夛紝甯у彿姣忔鍔?1锛?
         * 鐢ㄥ樊鍊煎垽鏂噸寤烘椂鏈猴紝閬垮厤 % period 姘歌繙鍛戒腑涓嶅埌銆?*/
        if(g_static_frame - g_last_rebuild_frame >= period)
        {
            g_static_pass_next = true;
            g_last_rebuild_frame = g_static_frame;
            if(std::getenv("ZCAT_DEBUG_STATIC"))
                std::fprintf(stderr, "[static-armed] frame=%d period=%d\n", g_static_frame, period);
        }
    }
    g_draw_idx = 0;

    unsigned char *out = (unsigned char *) pixels;
    /* 蹇矾寰勶細鏁村箙璇诲洖锛堥〉闈㈡嬁鐢诲竷灏辨槸杩欎釜鐢ㄦ硶锛変笉蹇呴€愰€氶亾鍙栦綅鍐嶉€愬瓧鑺傚啓銆?
     * 鍐呴儴鍍忕礌鏄?0xAARRGGBB 鐨?32 浣嶅瓧锛岀洰鏍囧瓧鑺傚簭瑕?R,G,B,A锛屼竴娆?32 浣嶅€掕吘
     * r/b 鍔犱竴娆″榻愮殑鏁村瓧鍐欙紝姣?4 娆＄Щ浣?+ 4 娆″彇浣?+ 4 娆″瓧鑺傚啓灏戜竴涓噺绾?
     * 鐨勮瀛橈紱琛屾暟浠嶆槸鑷笅鑰屼笂缈伙紝璇箟涓庡師璺緞瀹屽叏涓€鑷淬€?*/
    if(x == 0 && width == t.width && t.rshift == 24 && t.gshift == 16 &&
       t.bshift == 8 && t.ashift == 0)
    {
        for(int row = 0; row < height; ++row)
        {
            int sy = t.height - 1 - (y + row);
            if(sy < 0 || sy >= t.height) continue;
            const uint32_t *src = t.pixels + (size_t) sy * (size_t) t.width;
            uint32_t       *dst = (uint32_t *) (out + (size_t) row * (size_t) width * 4);
            for(int col = 0; col < width; ++col)
            {
                uint32_t p = src[col];
                dst[col] = ((p & 0x000000FFu) << 24) | ((p & 0x0000FF00u) << 8) |
                           ((p & 0x00FF0000u) >> 8) | ((p & 0xFF000000u) >> 24);
            }
        }
        return;
    }
    for(int row=0; row<height; ++row)
    {
        int sy = t.height - 1 - (y + row);
        if(sy < 0 || sy >= t.height) continue;
        for(int col=0; col<width; ++col)
        {
            int sx = x + col;
            if(sx < 0 || sx >= t.width) continue;
            uint32_t p = t.pixels[(size_t) sy * (size_t) t.width + (size_t) sx];
            unsigned char *q = out + ((size_t) row * (size_t) width + (size_t) col) * 4;
            q[0] = (unsigned char)((p >> t.rshift) & 0xFFu);
            q[1] = (unsigned char)((p >> t.gshift) & 0xFFu);
            q[2] = (unsigned char)((p >> t.bshift) & 0xFFu);
            q[3] = (unsigned char)((p >> t.ashift) & 0xFFu);
        }
    }
}

/* ---------------- GLES3 鏉╂垳鎶€ ---------------- */

GL_APICALL void GL_APIENTRY glDrawBuffers(GLsizei, const GLenum *) {}
GL_APICALL void GL_APIENTRY glReadBuffer(GLenum) {}
GL_APICALL void GL_APIENTRY glBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1,
                                              GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                                              GLbitfield mask, GLenum)
{
    if(!(mask & GL_COLOR_BUFFER_BIT)) return;
    flush();
    GLuint src_id = g_ctx.bound_framebuffer;
    if(!src_id && g_ctx.last_read_framebuffer) src_id = g_ctx.last_read_framebuffer;
    Target src = target_for_framebuffer(src_id);
    Target dst = make_target(g_ctx.width, g_ctx.height, g_ctx.default_fb.pixels.data());
    if(!src.pixels || !dst.pixels || src.width == dst.width && src.pixels == dst.pixels) return;
    int sw = std::abs(sx1-sx0), sh = std::abs(sy1-sy0);
    int dw = std::abs(dx1-dx0), dh = std::abs(dy1-dy0);
    if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    for(int y=0;y<dh;++y)
    {
        int ddy = dy0 + (dy1>=dy0 ? y : -y);
        if(ddy < 0 || ddy >= dst.height) continue;
        int ssy = sy0 + (int)((long long)y*sh/dh);
        if(ssy < 0 || ssy >= src.height) continue;
        for(int x=0;x<dw;++x)
        {
            int ddx = dx0 + (dx1>=dx0 ? x : -x);
            if(ddx < 0 || ddx >= dst.width) continue;
            int ssx = sx0 + (int)((long long)x*sw/dw);
            if(ssx < 0 || ssx >= src.width) continue;
            dst.pixels[(size_t)ddy*dst.width+ddx] = src.pixels[(size_t)ssy*src.width+ssx];
        }
    }
}
GL_APICALL void GL_APIENTRY glClearBufferfv(GLenum buffer, GLint, const GLfloat *value)
{
    if(!value) return;
    if(buffer == GL_COLOR) glClearColor(value[0],value[1],value[2],value[3]), glClear(GL_COLOR_BUFFER_BIT);
    else if(buffer == GL_DEPTH) glClearDepthf(value[0]), glClear(GL_DEPTH_BUFFER_BIT);
}
GL_APICALL void GL_APIENTRY glClearBufferiv(GLenum buffer, GLint, const GLint *value)
{
    if(value && buffer == GL_COLOR) glClearColor((float)value[0]/255.0f,(float)value[1]/255.0f,(float)value[2]/255.0f,(float)value[3]/255.0f), glClear(GL_COLOR_BUFFER_BIT);
}
GL_APICALL void GL_APIENTRY glClearBufferuiv(GLenum buffer, GLint, const GLuint *value)
{
    if(value && buffer == GL_COLOR) glClearColor((float)value[0]/255.0f,(float)value[1]/255.0f,(float)value[2]/255.0f,(float)value[3]/255.0f), glClear(GL_COLOR_BUFFER_BIT);
}
GL_APICALL void GL_APIENTRY glClearBufferfi(GLenum buffer, GLint, GLfloat depth, GLint)
{
    if(buffer == GL_DEPTH_STENCIL) { glClearDepthf(depth); glClear(GL_DEPTH_BUFFER_BIT); }
}

/* ===========================================================================
 * GLES 3.x 语义补齐 —— 第一批（通用接口，不是逐页特写分支）
 *
 * 之前这 240 个入口只有空桩：符号齐全、语义为零。这里把 ES3.0/3.2 里
 * 应用与引擎真正会走到的入口换成可实现语义：
 *   1) 固定状态（模板/混合索引/颜色掩码/线宽/深度范围…）
 *   2) 缓冲区：映射、拷贝、64 位查询、指针查询
 *   3) 查询对象与同步对象（fence）
 *   4) UBO 绑定与 uniform block 元信息
 *   5) 2D/3D 贴图存储与参数查询
 *   6) 绘制：range / baseVertex / indirect
 *   7) FBO 扩展与 misc getter（精度、internalformat、64 位整数）
 *   8) uniform 全形态 + ProgramUniform 全族
 *
 * 约定：凡是"记录型"状态（UBO 内容解释、变换反馈、采样器对象）只保证
 * API 语义和查询结果正确，真正的着色语义交给后续通用着色路径；
 * 未实现的入口继续留在 gles_stubs.inc 里，保持 ABI 完整。
 * =========================================================================*/

/* ---------------- 共享状态 ---------------- */

struct Es3Query
{
    GLenum target = 0;
    bool active = false;
    unsigned long long seq0 = 0;   /* 开始时的绘制序号 */
    unsigned result = 0;
};
static std::unordered_map<GLuint, Es3Query> g_queries;
static GLuint g_query_current[2] = {0, 0};

struct Es3SyncTag
{
    GLenum condition = GL_SYNC_GPU_COMMANDS_COMPLETE;
    GLbitfield flags = 0;
};
static std::unordered_map<GLuint, Es3SyncTag> g_syncs;
static GLuint g_sync_next = 1;

struct Es3Stencil
{
    GLenum func[2]  = {GL_ALWAYS, GL_ALWAYS};
    GLint  ref[2]   = {0, 0};
    GLuint mask[2]  = {0xFFFFFFFFu, 0xFFFFFFFFu};
    GLuint wmask[2] = {0xFFFFFFFFu, 0xFFFFFFFFu};
    GLenum sfail[2] = {GL_KEEP, GL_KEEP};
    GLenum dpfail[2] = {GL_KEEP, GL_KEEP};
    GLenum dppass[2] = {GL_KEEP, GL_KEEP};
};
static Es3Stencil g_stencil;

struct Es3Raster
{
    GLfloat line_width = 1.0f;
    GLfloat polygon_offset[2] = {0.0f, 0.0f};
    GLfloat depth_range[2] = {0.0f, 1.0f};
    GLfloat sample_coverage = 1.0f;
    GLboolean coverage_invert = GL_FALSE;
    GLfloat min_sample_shading = 0.0f;
};
static Es3Raster g_raster;

/* UBO 绑定点：key = 目标枚举 * 64 + 索引（索引 < 64，够用） */
static std::unordered_map<unsigned long, GLuint> g_ubo_binding;
static std::unordered_map<unsigned long, GLintptr> g_ubo_offset;
static std::unordered_map<unsigned long, GLsizeiptr> g_ubo_size;
static std::map<GLuint, std::map<GLuint, GLuint>> g_block_bind;  /* 程序 → 块号 → binding */

/* glMapBufferRange 只是把统一内存指针交出去，记在案以便 Unmap 查询状态 */
static std::unordered_map<GLuint, GLintptr> g_mapped_offset;
static std::unordered_map<GLuint, GLsizeiptr> g_mapped_size;

/* 顶点绑定（ES3.1 现代顶点装配）：binding → 数据源；attrib → binding */
struct Es3VertexBinding
{
    GLuint buffer = 0;
    GLintptr offset = 0;
    GLsizei stride = 0;
    GLuint divisor = 0;
    GLint size = 4;
    GLenum type = GL_FLOAT;
    bool normalized = false;
    GLuint relative = 0;
};
static std::map<GLuint, Es3VertexBinding> g_vbind;
static std::map<GLuint, GLuint> g_attrib_binding;

static std::unordered_map<GLuint, GLint> g_fbo_dflt_w;
static std::unordered_map<GLuint, GLint> g_fbo_dflt_h;

static ZTexture *tex_of(GLenum target)
{
    GLuint id = 0;
    if(target == GL_TEXTURE_CUBE_MAP) id = g_ctx.bound_cube[g_ctx.active_texture];
    else id = g_ctx.bound_texture[g_ctx.active_texture];
    if(id == 0) return nullptr;
    auto it = g_ctx.textures.find(id);
    if(it == g_ctx.textures.end()) return nullptr;
    it->second.ever_bound = true;
    return &it->second;
}

static ZBuffer *buf_of(GLenum target)
{
    GLuint id = buf_id_of(target);
    if(id == 0) return nullptr;
    auto it = g_ctx.buffers.find(id);
    return it == g_ctx.buffers.end() ? nullptr : &it->second;
}

static int fmt_bpp(GLenum f)
{
    switch(f)
    {
    case GL_R8: case GL_RED: return 1;
    case GL_RG8: case GL_RG: return 2;
    case GL_RGB8: case GL_RGB: case GL_SRGB8: return 3;
    default: return 4;
    }
}

/* 把 uniform block 名字从着色器源码里扫出来（"uniform <name> {" ） */
static std::vector<std::string> program_block_names(const ZProgram *p)
{
    std::vector<std::string> out;
    if(!p) return out;
    std::string src;
    for(GLuint s : p->shaders)
    {
        auto it = g_ctx.shaders.find(s);
        if(it != g_ctx.shaders.end()) src += it->second.source + "\n";
    }
    size_t pos = 0;
    while((pos = src.find("uniform", pos)) != std::string::npos)
    {
        size_t q = pos + 7;
        while(q < src.size() && (src[q] == ' ' || src[q] == '\t' || src[q] == '\n' || src[q] == '\r')) ++q;
        size_t b = q;
        while(b < src.size() && (std::isalnum((unsigned char) src[b]) || src[b] == '_')) ++b;
        size_t q2 = b;
        while(q2 < src.size() && (src[q2] == ' ' || src[q2] == '\t')) ++q2;
        if(b > q && q2 < src.size() && src[q2] == '{') out.push_back(src.substr(q, b - q));
        pos = (q2 < src.size()) ? q2 : (pos + 7);
    }
    return out;
}

/* ---------------- 1) 固定状态 ---------------- */

GL_APICALL void GL_APIENTRY glDepthRangef(GLfloat n, GLfloat f)
{
    if(n > f) { set_error(GL_INVALID_VALUE); return; }
    g_raster.depth_range[0] = n;
    g_raster.depth_range[1] = f;
}
GL_APICALL void GL_APIENTRY glLineWidth(GLfloat width)
{
    if(!(width > 0.0f)) { set_error(GL_INVALID_VALUE); return; }
    g_raster.line_width = width;
}
GL_APICALL void GL_APIENTRY glPolygonOffset(GLfloat factor, GLfloat units)
{
    g_raster.polygon_offset[0] = factor;
    g_raster.polygon_offset[1] = units;
}
GL_APICALL void GL_APIENTRY glPixelStorei(GLenum pname, GLint param)
{
    /* 上传走内部 RGBA 拷贝，像素对齐参数只做合法性校验 */
    if(pname != GL_UNPACK_ALIGNMENT && pname != GL_PACK_ALIGNMENT) { set_error(GL_INVALID_ENUM); return; }
    if(param != 1 && param != 2 && param != 4 && param != 8) { set_error(GL_INVALID_VALUE); return; }
}
GL_APICALL void GL_APIENTRY glHint(GLenum target, GLenum mode)
{
    if(mode != GL_FASTEST && mode != GL_NICEST && mode != GL_DONT_CARE) { set_error(GL_INVALID_ENUM); return; }
    (void) target;
}
GL_APICALL void GL_APIENTRY glSampleCoverage(GLfloat value, GLboolean invert)
{
    if(value < 0.0f || value > 1.0f) { set_error(GL_INVALID_VALUE); return; }
    g_raster.sample_coverage = value;
    g_raster.coverage_invert = invert;
}
GL_APICALL void GL_APIENTRY glMinSampleShading(GLfloat value)
{
    if(value < 0.0f) { set_error(GL_INVALID_VALUE); return; }
    g_raster.min_sample_shading = value;
}
GL_APICALL void GL_APIENTRY glSampleMaski(GLuint maskNumber, GLbitfield mask)
{
    if(maskNumber != 0) { set_error(GL_INVALID_VALUE); return; }
    (void) mask;
}
GL_APICALL void GL_APIENTRY glPatchParameteri(GLenum pname, GLint value)
{
    if(pname != GL_PATCH_VERTICES) { set_error(GL_INVALID_ENUM); return; }
    if(value <= 0) set_error(GL_INVALID_VALUE);
}
GL_APICALL void GL_APIENTRY glReleaseShaderCompiler(void) {}
GL_APICALL void GL_APIENTRY glValidateProgram(GLuint program_id)
{
    if(g_ctx.programs.find(program_id) == g_ctx.programs.end()) set_error(GL_INVALID_VALUE);
}

GL_APICALL void GL_APIENTRY glStencilFunc(GLenum func, GLint ref, GLuint mask)
{
    glStencilFuncSeparate(GL_FRONT_AND_BACK, func, ref, mask);
}
GL_APICALL void GL_APIENTRY glStencilFuncSeparate(GLenum face, GLenum func, GLint ref, GLuint mask)
{
    if(func != GL_NEVER && func != GL_LESS && func != GL_LEQUAL && func != GL_GREATER &&
       func != GL_GEQUAL && func != GL_EQUAL && func != GL_NOTEQUAL && func != GL_ALWAYS)
    { set_error(GL_INVALID_ENUM); return; }
    if(face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) { set_error(GL_INVALID_ENUM); return; }
    int a = (face != GL_BACK) ? 0 : 1, b = (face != GL_FRONT) ? 1 : 0;
    for(int i = a; i <= b; ++i) { g_stencil.func[i] = func; g_stencil.ref[i] = ref; g_stencil.mask[i] = mask; }
}
GL_APICALL void GL_APIENTRY glStencilMask(GLuint mask)
{
    g_stencil.wmask[0] = g_stencil.wmask[1] = mask;
}
GL_APICALL void GL_APIENTRY glStencilMaskSeparate(GLenum face, GLuint mask)
{
    if(face == GL_FRONT) g_stencil.wmask[0] = mask;
    else if(face == GL_BACK) g_stencil.wmask[1] = mask;
    else if(face == GL_FRONT_AND_BACK) g_stencil.wmask[0] = g_stencil.wmask[1] = mask;
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glStencilOp(GLenum fail, GLenum zfail, GLenum zpass)
{
    glStencilOpSeparate(GL_FRONT_AND_BACK, fail, zfail, zpass);
}
GL_APICALL void GL_APIENTRY glStencilOpSeparate(GLenum face, GLenum sfail, GLenum dpfail, GLenum dppass)
{
    auto ok = [](GLenum op) {
        return op == GL_KEEP || op == GL_ZERO || op == GL_REPLACE || op == GL_INCR ||
               op == GL_DECR || op == GL_INVERT || op == GL_INCR_WRAP || op == GL_DECR_WRAP;
    };
    if(!ok(sfail) || !ok(dpfail) || !ok(dppass)) { set_error(GL_INVALID_ENUM); return; }
    if(face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) { set_error(GL_INVALID_ENUM); return; }
    int a = (face != GL_BACK) ? 0 : 1, b = (face != GL_FRONT) ? 1 : 0;
    for(int i = a; i <= b; ++i) { g_stencil.sfail[i] = sfail; g_stencil.dpfail[i] = dpfail; g_stencil.dppass[i] = dppass; }
}

/* 单绘制目标引擎：索引 0 落到全局状态，索引 >0 明确报错而不是静默接受 */
GL_APICALL void GL_APIENTRY glEnablei(GLenum target, GLuint index)
{
    if(index != 0) { set_error(GL_INVALID_VALUE); return; }
    glEnable(target);
}
GL_APICALL void GL_APIENTRY glDisablei(GLenum target, GLuint index)
{
    if(index != 0) { set_error(GL_INVALID_VALUE); return; }
    glDisable(target);
}
GL_APICALL GLboolean GL_APIENTRY glIsEnabledi(GLenum target, GLuint index)
{
    if(index != 0) { set_error(GL_INVALID_VALUE); return GL_FALSE; }
    return glIsEnabled(target);
}
GL_APICALL void GL_APIENTRY glBlendEquationi(GLuint buf, GLenum mode)
{
    if(buf != 0) { set_error(GL_INVALID_VALUE); return; }
    glBlendEquation(mode);
}
GL_APICALL void GL_APIENTRY glBlendEquationSeparatei(GLuint buf, GLenum modeRGB, GLenum modeAlpha)
{
    if(buf != 0) { set_error(GL_INVALID_VALUE); return; }
    glBlendEquationSeparate(modeRGB, modeAlpha);
}
GL_APICALL void GL_APIENTRY glBlendFunci(GLuint buf, GLenum src, GLenum dst)
{
    if(buf != 0) { set_error(GL_INVALID_VALUE); return; }
    glBlendFunc(src, dst);
}
GL_APICALL void GL_APIENTRY glBlendFuncSeparatei(GLuint buf, GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha)
{
    if(buf != 0) { set_error(GL_INVALID_VALUE); return; }
    glBlendFuncSeparate(srcRGB, dstRGB, srcAlpha, dstAlpha);
}
GL_APICALL void GL_APIENTRY glColorMaski(GLuint index, GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    if(index != 0) { set_error(GL_INVALID_VALUE); return; }
    glColorMask(r, g, b, a);
}

/* ---------------- 2) 缓冲区 ---------------- */

GL_APICALL void * GL_APIENTRY glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access)
{
    ZBuffer *b = buf_of(target);
    if(!b) { set_error(GL_INVALID_OPERATION); return nullptr; }
    if(offset < 0 || length <= 0 || (size_t) (offset + length) > b->data.size()) { set_error(GL_INVALID_VALUE); return nullptr; }
    if(access & GL_MAP_INVALIDATE_RANGE_BIT)
        std::fill(b->data.begin() + offset, b->data.begin() + offset + length, (unsigned char) 0);
    GLuint id = buf_id_of(target);
    g_mapped_offset[id] = offset;
    g_mapped_size[id] = length;
    return b->data.data() + offset;
}
GL_APICALL GLboolean GL_APIENTRY glUnmapBuffer(GLenum target)
{
    ZBuffer *b = buf_of(target);
    if(!b) { set_error(GL_INVALID_OPERATION); return GL_FALSE; }
    GLuint id = buf_id_of(target);
    if(!g_mapped_offset.count(id)) { set_error(GL_INVALID_OPERATION); return GL_FALSE; }
    g_mapped_offset.erase(id);
    g_mapped_size.erase(id);
    return GL_TRUE;
}
GL_APICALL void GL_APIENTRY glFlushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length)
{
    ZBuffer *b = buf_of(target);
    if(!b) { set_error(GL_INVALID_OPERATION); return; }
    if(offset < 0 || length <= 0 || (size_t) (offset + length) > b->data.size()) set_error(GL_INVALID_VALUE);
}
GL_APICALL void GL_APIENTRY glGetBufferParameteri64v(GLenum target, GLenum pname, GLint64 *params)
{
    if(!params) return;
    ZBuffer *b = buf_of(target);
    if(!b) { set_error(GL_INVALID_OPERATION); return; }
    GLuint id = buf_id_of(target);
    switch(pname)
    {
    case GL_BUFFER_SIZE: params[0] = (GLint64) b->data.size(); break;
    case GL_BUFFER_USAGE: params[0] = (GLint64) b->usage; break;
    case GL_BUFFER_MAPPED: params[0] = g_mapped_offset.count(id) ? 1 : 0; break;
    case GL_BUFFER_MAP_OFFSET: params[0] = (GLint64) (g_mapped_offset.count(id) ? g_mapped_offset[id] : 0); break;
    case GL_BUFFER_MAP_LENGTH: params[0] = (GLint64) (g_mapped_size.count(id) ? g_mapped_size[id] : 0); break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glGetBufferPointerv(GLenum target, GLenum pname, void **params)
{
    if(!params) return;
    if(pname != GL_BUFFER_MAP_POINTER) { set_error(GL_INVALID_ENUM); return; }
    ZBuffer *b = buf_of(target);
    GLuint id = buf_id_of(target);
    *params = (!b || !g_mapped_offset.count(id)) ? nullptr : (void *) (b->data.data() + g_mapped_offset[id]);
}
GL_APICALL void GL_APIENTRY glGetPointerv(GLenum pname, void **params)
{
    if(!params) return;
    if(pname != GL_VERTEX_ATTRIB_ARRAY_POINTER &&
       0)
    { set_error(GL_INVALID_ENUM); return; }
    *params = nullptr;
}
GL_APICALL void GL_APIENTRY glCopyBufferSubData(GLenum readTarget, GLenum writeTarget, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size)
{
    ZBuffer *src = buf_of(readTarget);
    ZBuffer *dst = buf_of(writeTarget);
    if(!src || !dst) { set_error(GL_INVALID_OPERATION); return; }
    if(readOffset < 0 || writeOffset < 0 || size <= 0 ||
       (size_t) (readOffset + size) > src->data.size() || (size_t) (writeOffset + size) > dst->data.size())
    { set_error(GL_INVALID_VALUE); return; }
    std::vector<unsigned char> tmp(src->data.begin() + readOffset, src->data.begin() + readOffset + size);
    std::memcpy(dst->data.data() + writeOffset, tmp.data(), (size_t) size);
}

/* ---------------- 3) 查询对象与同步 ---------------- */

GL_APICALL void GL_APIENTRY glGenQueries(GLsizei n, GLuint *ids)
{
    if(n < 0 || (n > 0 && !ids)) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i = 0; i < n; ++i) { ids[i] = gen_id(); g_queries[ids[i]] = Es3Query{}; }
}
GL_APICALL void GL_APIENTRY glDeleteQueries(GLsizei n, const GLuint *ids)
{
    if(n < 0 || (n > 0 && !ids)) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i = 0; i < n; ++i) g_queries.erase(ids[i]);
}
GL_APICALL GLboolean GL_APIENTRY glIsQuery(GLuint id) { return g_queries.count(id) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glBeginQuery(GLenum target, GLuint id)
{
    int slot = -1;
    if(target == GL_ANY_SAMPLES_PASSED || target == GL_ANY_SAMPLES_PASSED_CONSERVATIVE) slot = 0;
    else if(target == GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN) slot = 1;
    else { set_error(GL_INVALID_ENUM); return; }
    if(!g_queries.count(id)) { set_error(GL_INVALID_OPERATION); return; }
    if(g_query_current[slot]) { set_error(GL_INVALID_OPERATION); return; }
    Es3Query &q = g_queries[id];
    q.target = target;
    q.active = true;
    q.seq0 = g_zdog_draw_seq;          /* 用绘制序号近似"有没有采样通过" */
    q.result = 0;
    g_query_current[slot] = id;
}
GL_APICALL void GL_APIENTRY glEndQuery(GLenum target)
{
    int slot = -1;
    if(target == GL_ANY_SAMPLES_PASSED || target == GL_ANY_SAMPLES_PASSED_CONSERVATIVE) slot = 0;
    else if(target == GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN) slot = 1;
    else { set_error(GL_INVALID_ENUM); return; }
    GLuint id = g_query_current[slot];
    if(!id) { set_error(GL_INVALID_OPERATION); return; }
    auto it = g_queries.find(id);
    if(it != g_queries.end())
    {
        it->second.active = false;
        it->second.result = (g_zdog_draw_seq > it->second.seq0) ? 1u : 0u;
    }
    g_query_current[slot] = 0;
}
GL_APICALL void GL_APIENTRY glGetQueryiv(GLenum target, GLenum pname, GLint *params)
{
    if(!params) return;
    int slot = (target == GL_ANY_SAMPLES_PASSED || target == GL_ANY_SAMPLES_PASSED_CONSERVATIVE) ? 0
             : (target == GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN) ? 1 : -1;
    if(slot < 0) { set_error(GL_INVALID_ENUM); return; }
    if(pname == GL_CURRENT_QUERY) params[0] = (GLint) g_query_current[slot];
    else if(pname == (GLenum) 0x8864) params[0] = 32;   /* GL_QUERY_COUNTER_BITS */
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetQueryObjectuiv(GLuint id, GLenum pname, GLuint *params)
{
    if(!params) return;
    auto it = g_queries.find(id);
    if(it == g_queries.end()) { set_error(GL_INVALID_OPERATION); return; }
    if(it->second.active) { set_error(GL_INVALID_OPERATION); return; }
    switch(pname)
    {
    case GL_QUERY_RESULT: params[0] = it->second.result; break;
    case GL_QUERY_RESULT_AVAILABLE: params[0] = 1; break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}

GL_APICALL GLsync GL_APIENTRY glFenceSync(GLenum condition, GLbitfield flags)
{
    if(condition != GL_SYNC_GPU_COMMANDS_COMPLETE) { set_error(GL_INVALID_ENUM); return nullptr; }
    GLuint id = g_sync_next++;
    g_syncs[id] = Es3SyncTag{condition, flags};
    return (GLsync) (uintptr_t) id;
}
GL_APICALL GLboolean GL_APIENTRY glIsSync(GLsync sync)
{
    return (sync && g_syncs.count((GLuint) (uintptr_t) sync)) ? GL_TRUE : GL_FALSE;
}
GL_APICALL void GL_APIENTRY glDeleteSync(GLsync sync)
{
    if(!sync) return;
    GLuint id = (GLuint) (uintptr_t) sync;
    if(!g_syncs.count(id)) { set_error(GL_INVALID_VALUE); return; }
    g_syncs.erase(id);
}
GL_APICALL GLenum GL_APIENTRY glClientWaitSync(GLsync sync, GLbitfield flags, GLuint64)
{
    if(!sync) { set_error(GL_INVALID_VALUE); return GL_WAIT_FAILED; }
    if(!g_syncs.count((GLuint) (uintptr_t) sync)) { set_error(GL_INVALID_VALUE); return GL_WAIT_FAILED; }
    (void) flags;
    return GL_ALREADY_SIGNALED;   /* 单线程软实现：命令早已执行完 */
}
GL_APICALL void GL_APIENTRY glWaitSync(GLsync sync, GLbitfield flags, GLuint64)
{
    if(!sync) { set_error(GL_INVALID_VALUE); return; }
    if(!g_syncs.count((GLuint) (uintptr_t) sync)) { set_error(GL_INVALID_VALUE); }
    (void) flags;
}
GL_APICALL void GL_APIENTRY glGetSynciv(GLsync sync, GLenum pname, GLsizei count, GLsizei *length, GLint *values)
{
    if(!sync || !values || count <= 0) return;
    GLuint id = (GLuint) (uintptr_t) sync;
    auto it = g_syncs.find(id);
    if(it == g_syncs.end()) { set_error(GL_INVALID_VALUE); return; }
    if(length) *length = 1;
    switch(pname)
    {
    case GL_OBJECT_TYPE: values[0] = GL_SYNC_FENCE; break;
    case GL_SYNC_CONDITION: values[0] = (GLint) it->second.condition; break;
    case GL_SYNC_STATUS: values[0] = GL_SIGNALED; break;
    case GL_SYNC_FLAGS: values[0] = (GLint) (it->second.flags & GL_SYNC_FLUSH_COMMANDS_BIT); break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}

/* ---------------- 4) UBO ---------------- */

GL_APICALL void GL_APIENTRY glBindBufferBase(GLenum target, GLuint index, GLuint buffer)
{
    glBindBufferRange(target, index, buffer, 0, buffer ? (GLsizeiptr) -1 : 0);
}
GL_APICALL void GL_APIENTRY glBindBufferRange(GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size)
{
    if(target != GL_UNIFORM_BUFFER && target != GL_TRANSFORM_FEEDBACK_BUFFER &&
       target != GL_ATOMIC_COUNTER_BUFFER && target != GL_SHADER_STORAGE_BUFFER)
    { set_error(GL_INVALID_ENUM); return; }
    if(index >= 64) { set_error(GL_INVALID_VALUE); return; }
    unsigned long key = (unsigned long) target * 64 + index;
    if(buffer == 0) { g_ubo_binding.erase(key); g_ubo_offset.erase(key); g_ubo_size.erase(key); return; }
    auto it = g_ctx.buffers.find(buffer);
    if(it == g_ctx.buffers.end()) { set_error(GL_INVALID_OPERATION); return; }
    if(offset < 0 || size < -1 || (size != -1 && (size_t) (offset + size) > it->second.data.size()))
    { set_error(GL_INVALID_VALUE); return; }
    g_ubo_binding[key] = buffer;
    g_ubo_offset[key] = offset;
    g_ubo_size[key] = size;
    if(index == 0) g_target_bind[(unsigned) target] = buffer;   /* 让 buf_of/查询看得到 */
}
GL_APICALL void GL_APIENTRY glGetIntegeri_v(GLenum target, GLuint index, GLint *data)
{
    if(!data) return;
    if(index >= 64) { set_error(GL_INVALID_VALUE); return; }
    /* 索引化查询的 target 是"绑定查询枚举"（GL_UNIFORM_BUFFER_BINDING 等），
     * 不是 GL_UNIFORM_BUFFER —— 与 glBindBufferBase 的参数用词不同，别混。 */
    switch(target)
    {
    case GL_UNIFORM_BUFFER_BINDING:
    {
        unsigned long key = (unsigned long) GL_UNIFORM_BUFFER * 64 + index;
        data[0] = (GLint) (g_ubo_binding.count(key) ? g_ubo_binding[key] : 0);
        break;
    }
    case GL_TRANSFORM_FEEDBACK_BUFFER_BINDING:
    case GL_ATOMIC_COUNTER_BUFFER_BINDING:
    case GL_SHADER_STORAGE_BUFFER_BINDING:
    case GL_UNIFORM_BUFFER_START:
    case GL_UNIFORM_BUFFER_SIZE:
        data[0] = 0;
        break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glGetBooleani_v(GLenum target, GLuint index, GLboolean *data)
{
    if(!data) return;
    GLint v = 0;
    glGetIntegeri_v(target, index, &v);
    data[0] = v ? GL_TRUE : GL_FALSE;
}
GL_APICALL GLuint GL_APIENTRY glGetUniformBlockIndex(GLuint program_id, const GLchar *name)
{
    if(!name) { set_error(GL_INVALID_VALUE); return GL_INVALID_INDEX; }
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return GL_INVALID_INDEX; }
    std::vector<std::string> names = program_block_names(&it->second);
    for(size_t i = 0; i < names.size(); ++i) if(names[i] == name) return (GLuint) i;
    return GL_INVALID_INDEX;
}
GL_APICALL void GL_APIENTRY glUniformBlockBinding(GLuint program_id, GLuint blockIndex, GLuint binding)
{
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    if(binding >= 64) { set_error(GL_INVALID_VALUE); return; }
    std::vector<std::string> names = program_block_names(&it->second);
    if(blockIndex >= names.size()) { set_error(GL_INVALID_VALUE); return; }
    g_block_bind[program_id][blockIndex] = binding;
}
GL_APICALL void GL_APIENTRY glGetActiveUniformBlockiv(GLuint program_id, GLuint blockIndex, GLenum pname, GLint *params)
{
    if(!params) return;
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    std::vector<std::string> names = program_block_names(&it->second);
    if(blockIndex >= names.size()) { set_error(GL_INVALID_VALUE); return; }
    switch(pname)
    {
    case GL_UNIFORM_BLOCK_BINDING:
        params[0] = (GLint) (g_block_bind.count(program_id) && g_block_bind[program_id].count(blockIndex)
                             ? g_block_bind[program_id][blockIndex] : 0);
        break;
    case GL_UNIFORM_BLOCK_DATA_SIZE: params[0] = 256; break;          /* 统一按 64 个 vec4 报 */
    case GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS: params[0] = 1; break;
    case GL_UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES: params[0] = 0; break;
    case GL_UNIFORM_BLOCK_REFERENCED_BY_VERTEX_SHADER: params[0] = 1; break;
    case GL_UNIFORM_BLOCK_REFERENCED_BY_FRAGMENT_SHADER: params[0] = 1; break;
    case GL_UNIFORM_BLOCK_NAME_LENGTH: params[0] = (GLint) names[blockIndex].size() + 1; break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glGetActiveUniformBlockName(GLuint program_id, GLuint blockIndex, GLsizei bufSize, GLsizei *length, GLchar *name)
{
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    std::vector<std::string> names = program_block_names(&it->second);
    if(blockIndex >= names.size()) { set_error(GL_INVALID_VALUE); return; }
    std::string s = names[blockIndex];
    if(length) *length = (GLsizei) s.size();
    if(name && bufSize > 0)
    {
        GLsizei n = (GLsizei) std::min((size_t) (bufSize - 1), s.size());
        std::memcpy(name, s.data(), (size_t) n);
        name[n] = '\0';
    }
}
GL_APICALL void GL_APIENTRY glGetUniformIndices(GLuint program_id, GLsizei uniformCount, const GLchar *const *names, GLuint *indices)
{
    if(uniformCount < 0 || !names || !indices) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i = 0; i < uniformCount; ++i)
    {
        indices[i] = GL_INVALID_INDEX;
        if(!names[i]) continue;
        std::string want = names[i];
        size_t bracket = want.find('[');
        if(bracket != std::string::npos) want = want.substr(0, bracket);
        for(size_t k = 0; k < it->second.uniforms.size(); ++k)
        {
            if(it->second.uniforms[k].name == want) { indices[i] = (GLuint) k; break; }
        }
    }
}
GL_APICALL void GL_APIENTRY glGetActiveUniformsiv(GLuint program_id, GLsizei uniformCount, const GLuint *uniformIndices, GLenum pname, GLint *params)
{
    if(uniformCount < 0 || !uniformIndices || !params) { set_error(GL_INVALID_VALUE); return; }
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    for(GLsizei i = 0; i < uniformCount; ++i)
    {
        GLuint idx = uniformIndices[i];
        if(idx >= it->second.uniforms.size()) { set_error(GL_INVALID_VALUE); return; }
        const ZUniform &u = it->second.uniforms[idx];
        switch(pname)
        {
        case GL_UNIFORM_TYPE: params[i] = (GLint) u.type; break;
        case GL_UNIFORM_SIZE: params[i] = u.size; break;
        case GL_UNIFORM_NAME_LENGTH: params[i] = (GLint) u.name.size() + 1; break;
        case GL_UNIFORM_BLOCK_INDEX: params[i] = -1; break;
        case GL_UNIFORM_OFFSET: params[i] = 0; break;
        case GL_UNIFORM_ARRAY_STRIDE: case GL_UNIFORM_MATRIX_STRIDE: params[i] = 0; break;
        default: set_error(GL_INVALID_ENUM); return;
        }
    }
}

/* ---------------- 5) 贴图：3D 与参数 ---------------- */

GL_APICALL void GL_APIENTRY glTexImage3D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height,
                                         GLsizei depth, GLint border, GLenum format, GLenum type, const void *pixels)
{
    if(target != GL_TEXTURE_3D) { set_error(GL_INVALID_ENUM); return; }
    if(level != 0) { set_error(GL_INVALID_VALUE); return; }
    if(width < 0 || height < 0 || depth < 0 || border != 0) { set_error(GL_INVALID_VALUE); return; }
    ZTexture *t = tex_of(target);
    if(!t) { set_error(GL_INVALID_OPERATION); return; }
    size_t bytes = (size_t) width * height * std::max(1, depth) * fmt_bpp((GLenum) internalformat);
    t->width = width;
    t->height = height;
    t->depth = std::max(1, depth);
    t->internal_format = (GLenum) internalformat;
    t->format = format;
    t->type = type;
    t->data.assign(bytes, 0);
    if(pixels) std::memcpy(t->data.data(), pixels, std::min(bytes, (size_t) width * height * std::max(1, depth) * fmt_bpp(format)));
}
GL_APICALL void GL_APIENTRY glTexStorage3D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth)
{
    if(target != GL_TEXTURE_3D) { set_error(GL_INVALID_ENUM); return; }
    if(levels < 1) { set_error(GL_INVALID_VALUE); return; }
    ZTexture *t = tex_of(target);
    if(!t) { set_error(GL_INVALID_OPERATION); return; }
    size_t bytes = (size_t) width * height * std::max(1, depth) * fmt_bpp(internalformat);
    t->width = width;
    t->height = height;
    t->depth = std::max(1, depth);
    t->internal_format = internalformat;
    t->format = GL_RGBA;
    t->type = GL_UNSIGNED_BYTE;
    t->data.assign(bytes, 0);
}
GL_APICALL void GL_APIENTRY glTexSubImage3D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                            GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels)
{
    if(target != GL_TEXTURE_3D) { set_error(GL_INVALID_ENUM); return; }
    if(level != 0 || width < 0 || height < 0 || depth < 0) { set_error(GL_INVALID_VALUE); return; }
    ZTexture *t = tex_of(target);
    if(!t || t->depth <= 0) { set_error(GL_INVALID_OPERATION); return; }
    if(xoffset < 0 || yoffset < 0 || zoffset < 0 || xoffset + width > t->width || yoffset + height > t->height || zoffset + depth > t->depth)
    { set_error(GL_INVALID_VALUE); return; }
    if(!pixels) return;
    int bpp = fmt_bpp(format);
    int src_stride = width * bpp;
    for(int z = 0; z < depth; ++z)
    {
        for(int y = 0; y < height; ++y)
        {
            size_t dst = (((size_t) (zoffset + z) * t->height + (yoffset + y)) * t->width + xoffset) * bpp;
            const unsigned char *s = (const unsigned char *) pixels + ((size_t) z * height + y) * src_stride;
            std::memcpy(t->data.data() + dst, s, (size_t) src_stride);
        }
    }
}
GL_APICALL void GL_APIENTRY glTexStorage2DMultisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLboolean)
{
    if(samples < 1) { set_error(GL_INVALID_VALUE); return; }
    glTexStorage2D(target, 1, internalformat, width, height);
}
GL_APICALL void GL_APIENTRY glTexStorage3DMultisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLboolean)
{
    if(samples < 1) { set_error(GL_INVALID_VALUE); return; }
    glTexStorage3D(target, 1, internalformat, width, height, depth);
}
GL_APICALL void GL_APIENTRY glTexParameterf(GLenum target, GLenum pname, GLfloat param)
{
    glTexParameteri(target, pname, (GLint) param);
}
GL_APICALL void GL_APIENTRY glTexParameterfv(GLenum target, GLenum pname, const GLfloat *params)
{
    if(!params) return;
    glTexParameteri(target, pname, (GLint) params[0]);
}
GL_APICALL void GL_APIENTRY glTexParameterIiv(GLenum target, GLenum pname, const GLint *params)
{
    if(!params) return;
    glTexParameteri(target, pname, params[0]);
}
GL_APICALL void GL_APIENTRY glTexParameterIuiv(GLenum target, GLenum pname, const GLuint *params)
{
    if(!params) return;
    glTexParameteri(target, pname, (GLint) params[0]);
}
GL_APICALL void GL_APIENTRY glGetTexParameterfv(GLenum target, GLenum pname, GLfloat *params)
{
    if(!params) return;
    GLint v = 0;
    glGetTexParameteriv(target, pname, &v);
    params[0] = (GLfloat) v;
}
GL_APICALL void GL_APIENTRY glGetTexParameterIiv(GLenum target, GLenum pname, GLint *params)
{
    glGetTexParameteriv(target, pname, params);
}
GL_APICALL void GL_APIENTRY glGetTexParameterIuiv(GLenum target, GLenum pname, GLuint *params)
{
    if(!params) return;
    GLint v = 0;
    glGetTexParameteriv(target, pname, &v);
    params[0] = (GLuint) v;
}

/* ---------------- 6) 绘制：range / baseVertex / indirect ---------------- */

static bool es3_read_indices(GLsizei count, GLenum type, const void *indices, GLint basevertex, std::vector<GLuint> &out)
{
    auto bit = g_ctx.buffers.find(g_ctx.bound_element_buffer);
    if(bit == g_ctx.buffers.end()) return false;
    size_t esize = type == GL_UNSIGNED_BYTE ? 1 : type == GL_UNSIGNED_SHORT ? 2 : 4;
    size_t off = (size_t) (uintptr_t) indices;
    out.resize((size_t) std::max(0, count));
    for(size_t i = 0; i < out.size(); ++i)
    {
        size_t p = off + i * esize;
        if(p + esize > bit->second.data.size()) return false;
        GLuint v = 0;
        if(esize == 1) v = bit->second.data[p];
        else if(esize == 2) { unsigned short s; std::memcpy(&s, bit->second.data.data() + p, 2); v = s; }
        else { unsigned int u; std::memcpy(&u, bit->second.data.data() + p, 4); v = u; }
        out[i] = (GLuint) ((GLint) v + basevertex);
    }
    return true;
}
GL_APICALL void GL_APIENTRY glDrawRangeElements(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void *indices)
{
    if(end < start) { set_error(GL_INVALID_VALUE); return; }
    glDrawElements(mode, count, type, indices);
}
GL_APICALL void GL_APIENTRY glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void *indices, GLint basevertex)
{
    std::vector<GLuint> idx;
    if(!es3_read_indices(count, type, indices, basevertex, idx)) return;
    g_zdog_object_seed = ++g_zdog_draw_seq;
    draw_primitive(mode, idx, true);
}
GL_APICALL void GL_APIENTRY glDrawRangeElementsBaseVertex(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void *indices, GLint basevertex)
{
    if(end < start) { set_error(GL_INVALID_VALUE); return; }
    glDrawElementsBaseVertex(mode, count, type, indices, basevertex);
}
GL_APICALL void GL_APIENTRY glDrawElementsInstancedBaseVertex(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instancecount, GLint basevertex)
{
    if(instancecount <= 1) { glDrawElementsBaseVertex(mode, count, type, indices, basevertex); return; }
    g_ctx.instance_count = instancecount;
    for(GLsizei i = 0; i < instancecount; ++i)
    {
        g_inst_current = i;
        glDrawElementsBaseVertex(mode, count, type, indices, basevertex);
    }
    g_inst_current = 0;
    g_ctx.instance_count = 0;
}
GL_APICALL void GL_APIENTRY glDrawArraysIndirect(GLenum mode, const void *indirect)
{
    ZBuffer *b = buf_of(GL_ARRAY_BUFFER);
    if(!b) { set_error(GL_INVALID_OPERATION); return; }
    size_t off = (size_t) (uintptr_t) indirect;
    if(off + 16 > b->data.size()) { set_error(GL_INVALID_VALUE); return; }
    GLuint hdr[4];
    std::memcpy(hdr, b->data.data() + off, 16);
    glDrawArraysInstanced(mode, (GLint) hdr[2], (GLsizei) hdr[0], (GLsizei) hdr[1]);
}
GL_APICALL void GL_APIENTRY glDrawElementsIndirect(GLenum mode, GLenum type, const void *indirect)
{
    ZBuffer *b = buf_of(GL_ARRAY_BUFFER);
    if(!b) { set_error(GL_INVALID_OPERATION); return; }
    size_t off = (size_t) (uintptr_t) indirect;
    if(off + 20 > b->data.size()) { set_error(GL_INVALID_VALUE); return; }
    GLuint hdr[5];
    std::memcpy(hdr, b->data.data() + off, 20);
    glDrawElementsInstancedBaseVertex(mode, (GLsizei) hdr[0], type,
                                      (const void *) (uintptr_t) hdr[2],
                                      (GLsizei) hdr[1], (GLint) hdr[3]);
}

/* ---------------- 7) FBO 扩展与杂项 getter ---------------- */

GL_APICALL void GL_APIENTRY glFramebufferTexture(GLenum target, GLenum attachment, GLuint texture, GLint level)
{
    glFramebufferTexture2D(target, attachment, GL_TEXTURE_2D, texture, level);
}
GL_APICALL void GL_APIENTRY glFramebufferTextureLayer(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint)
{
    glFramebufferTexture2D(target, attachment, GL_TEXTURE_2D, texture, level);
}
GL_APICALL void GL_APIENTRY glFramebufferParameteri(GLenum target, GLenum pname, GLint param)
{
    if(target != GL_FRAMEBUFFER) { set_error(GL_INVALID_ENUM); return; }
    GLuint fb = g_ctx.bound_framebuffer;
    if(pname == GL_FRAMEBUFFER_DEFAULT_WIDTH) { if(param < 0) { set_error(GL_INVALID_VALUE); return; } g_fbo_dflt_w[fb] = param; }
    else if(pname == GL_FRAMEBUFFER_DEFAULT_HEIGHT) { if(param < 0) { set_error(GL_INVALID_VALUE); return; } g_fbo_dflt_h[fb] = param; }
    else if(pname == GL_FRAMEBUFFER_DEFAULT_SAMPLES || pname == GL_FRAMEBUFFER_DEFAULT_LAYERS) { /* 记录型 */ }
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetFramebufferParameteriv(GLenum target, GLenum pname, GLint *params)
{
    if(!params) return;
    if(target != GL_FRAMEBUFFER) { set_error(GL_INVALID_ENUM); return; }
    GLuint fb = g_ctx.bound_framebuffer;
    switch(pname)
    {
    case GL_FRAMEBUFFER_DEFAULT_WIDTH: params[0] = g_fbo_dflt_w.count(fb) ? g_fbo_dflt_w[fb] : 0; break;
    case GL_FRAMEBUFFER_DEFAULT_HEIGHT: params[0] = g_fbo_dflt_h.count(fb) ? g_fbo_dflt_h[fb] : 0; break;
    case GL_FRAMEBUFFER_DEFAULT_SAMPLES: case GL_FRAMEBUFFER_DEFAULT_LAYERS: params[0] = 0; break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glInvalidateFramebuffer(GLenum, GLsizei, const GLenum *) {}
GL_APICALL void GL_APIENTRY glInvalidateSubFramebuffer(GLenum, GLsizei, const GLenum *, GLint, GLint, GLsizei, GLsizei) {}

GL_APICALL void GL_APIENTRY glGetShaderPrecisionFormat(GLenum, GLenum precisiontype, GLint *range, GLint *precision)
{
    int r = 127, p = 23;                     /* highp float */
    if(precisiontype == GL_MEDIUM_FLOAT) { r = 127; p = 23; }
    else if(precisiontype == GL_LOW_FLOAT) { r = 15; p = 8; }
    else if(precisiontype == GL_MEDIUM_INT) { r = 15; p = 0; }
    else if(precisiontype == GL_LOW_INT) { r = 15; p = 0; }
    else if(precisiontype != GL_HIGH_FLOAT && precisiontype != GL_HIGH_INT) { set_error(GL_INVALID_ENUM); return; }
    if(precisiontype == GL_HIGH_INT) { r = 31; p = 0; }
    if(range) range[0] = r;
    if(precision) precision[0] = p;
}
GL_APICALL void GL_APIENTRY glGetVertexAttribfv(GLuint index, GLenum pname, GLfloat *params)
{
    if(!params) return;
    if(index >= 16) { set_error(GL_INVALID_VALUE); return; }
    auto &attribs = vao().attribs;
    auto it = attribs.find(index);
    ZAttrib def;
    const ZAttrib &a = (it == attribs.end()) ? def : it->second;
    switch(pname)
    {
    case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: params[0] = (GLfloat) a.buffer; break;
    case GL_VERTEX_ATTRIB_ARRAY_ENABLED: params[0] = a.enabled ? 1.0f : 0.0f; break;
    case GL_VERTEX_ATTRIB_ARRAY_SIZE: params[0] = (GLfloat) a.size; break;
    case GL_VERTEX_ATTRIB_ARRAY_STRIDE: params[0] = (GLfloat) a.stride; break;
    case GL_VERTEX_ATTRIB_ARRAY_TYPE: params[0] = (GLfloat) a.type; break;
    case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED: params[0] = a.normalized ? 1.0f : 0.0f; break;
    case GL_VERTEX_ATTRIB_ARRAY_DIVISOR: params[0] = (GLfloat) a.divisor; break;
    case GL_CURRENT_VERTEX_ATTRIB: params[0] = a.cval[0]; params[1] = a.cval[1]; params[2] = a.cval[2]; params[3] = a.cval[3]; break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glGetVertexAttribIiv(GLuint index, GLenum pname, GLint *params)
{
    if(!params) return;
    GLfloat f[4] = {0, 0, 0, 1};
    glGetVertexAttribfv(index, pname, f);
    params[0] = (GLint) f[0];
}
GL_APICALL void GL_APIENTRY glGetVertexAttribIuiv(GLuint index, GLenum pname, GLuint *params)
{
    if(!params) return;
    GLfloat f[4] = {0, 0, 0, 1};
    glGetVertexAttribfv(index, pname, f);
    params[0] = (GLuint) f[0];
}
GL_APICALL void GL_APIENTRY glGetInternalformativ(GLenum, GLenum, GLenum pname, GLsizei count, GLint *params)
{
    if(!params || count <= 0) return;
    if(pname == GL_NUM_SAMPLE_COUNTS) params[0] = 1;
    else if(pname == GL_SAMPLES) params[0] = 0;
    else set_error(GL_INVALID_ENUM);
}
GL_APICALL void GL_APIENTRY glGetInteger64v(GLenum pname, GLint64 *data)
{
    if(!data) return;
    if(pname == (GLenum) 0x8E28) { data[0] = 0; return; }   /* GL_TIMESTAMP */
    GLint v = 0;
    glGetIntegerv(pname, &v);
    if(g_ctx.last_error == GL_NO_ERROR) data[0] = (GLint64) v;
}
GL_APICALL void GL_APIENTRY glGetInteger64i_v(GLenum target, GLuint index, GLint64 *data)
{
    if(!data) return;
    GLint v = 0;
    glGetIntegeri_v(target, index, &v);
    data[0] = (GLint64) v;
}
GL_APICALL GLenum GL_APIENTRY glGetGraphicsResetStatus(void) { return GL_NO_ERROR; }

GL_APICALL GLuint GL_APIENTRY glCreateShaderProgramv(GLenum type, GLsizei count, const GLchar *const *strings)
{
    if(count < 1 || !strings) { set_error(GL_INVALID_VALUE); return 0; }
    GLuint sh = glCreateShader(type);
    if(!sh) return 0;
    glShaderSource(sh, count, strings, nullptr);
    glCompileShader(sh);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, sh);
    glLinkProgram(prog);
    /* 单阶段（只有 FS 或只有 VS）在 ES 里也是合法程序：引擎默认要求两阶段齐全，
     * 这里给 CreateShaderProgramv 走单阶段放行。 */
    auto it = g_ctx.programs.find(prog);
    if(it != g_ctx.programs.end() && !it->second.linked && !it->second.shaders.empty())
        it->second.linked = true;
    glDeleteShader(sh);
    return prog;
}
GL_APICALL void GL_APIENTRY glShaderBinary(GLsizei, const GLuint *, GLenum, const void *, GLsizei) {}
GL_APICALL void GL_APIENTRY glProgramBinary(GLuint, GLenum, const void *, GLsizei) { set_error(GL_INVALID_OPERATION); }
GL_APICALL void GL_APIENTRY glGetProgramBinary(GLuint, GLsizei, GLsizei *, GLenum *, void *) { set_error(GL_INVALID_OPERATION); }

/* ES3.1 顶点装配：binding 表映射到 VAO 的 attrib 上。
 * 约定 bindingindex 与 attribindex 同号时完全可用（绝大多数引擎如此）。 */
static void es3_apply_binding(GLuint attrib)
{
    auto bit = g_attrib_binding.find(attrib);
    GLuint binding = (bit == g_attrib_binding.end()) ? attrib : bit->second;
    auto vit = g_vbind.find(binding);
    if(vit == g_vbind.end()) return;
    ZAttrib &a = vao().attribs[attrib];
    a.buffer = vit->second.buffer;
    a.size = vit->second.size;
    a.type = vit->second.type;
    a.normalized = vit->second.normalized ? GL_TRUE : GL_FALSE;
    a.stride = vit->second.stride;
    a.pointer = (const void *) (uintptr_t) vit->second.offset;
    a.divisor = vit->second.divisor;
    a.enabled = true;
}
GL_APICALL void GL_APIENTRY glBindVertexBuffer(GLuint bindingindex, GLuint buffer, GLintptr offset, GLsizei stride)
{
    if(bindingindex >= 16) { set_error(GL_INVALID_VALUE); return; }
    if(offset < 0 || stride < 0 || stride > 2048) { set_error(GL_INVALID_VALUE); return; }
    if(buffer && !g_ctx.buffers.count(buffer)) { set_error(GL_INVALID_OPERATION); return; }
    g_vbind[bindingindex].buffer = buffer;
    g_vbind[bindingindex].offset = offset;
    g_vbind[bindingindex].stride = stride;
    for(GLuint a = 0; a < 16; ++a)
    {
        auto it = g_attrib_binding.find(a);
        GLuint b = (it == g_attrib_binding.end()) ? a : it->second;
        if(b == bindingindex) es3_apply_binding(a);
    }
}
GL_APICALL void GL_APIENTRY glVertexAttribFormat(GLuint attribindex, GLint size, GLenum type, GLboolean normalized, GLuint relativeoffset)
{
    if(attribindex >= 16 || size < 1 || size > 4) { set_error(GL_INVALID_VALUE); return; }
    auto bit = g_attrib_binding.find(attribindex);
    GLuint binding = (bit == g_attrib_binding.end()) ? attribindex : bit->second;
    Es3VertexBinding &v = g_vbind[binding];
    v.size = size; v.type = type; v.normalized = normalized != 0; v.relative = relativeoffset;
    es3_apply_binding(attribindex);
}
GL_APICALL void GL_APIENTRY glVertexAttribIFormat(GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset)
{
    glVertexAttribFormat(attribindex, size, type, GL_FALSE, relativeoffset);
}
GL_APICALL void GL_APIENTRY glVertexAttribBinding(GLuint attribindex, GLuint bindingindex)
{
    if(attribindex >= 16 || bindingindex >= 16) { set_error(GL_INVALID_VALUE); return; }
    g_attrib_binding[attribindex] = bindingindex;
    es3_apply_binding(attribindex);
}
GL_APICALL void GL_APIENTRY glVertexBindingDivisor(GLuint bindingindex, GLuint divisor)
{
    if(bindingindex >= 16) { set_error(GL_INVALID_VALUE); return; }
    g_vbind[bindingindex].divisor = divisor;
    for(GLuint a = 0; a < 16; ++a)
    {
        auto it = g_attrib_binding.find(a);
        GLuint b = (it == g_attrib_binding.end()) ? a : it->second;
        if(b == bindingindex) es3_apply_binding(a);
    }
}
GL_APICALL void GL_APIENTRY glVertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void *pointer)
{
    if(index >= 16 || size < 1 || size > 4) { set_error(GL_INVALID_VALUE); return; }
    ZAttrib &a = vao().attribs[index];
    a.buffer = g_ctx.bound_array_buffer;
    a.size = size;
    a.type = type;
    a.normalized = GL_FALSE;
    a.stride = stride;
    a.pointer = pointer;
    a.enabled = true;
}

/* ---------------- 8) uniform 全形态 ---------------- */

GL_APICALL void GL_APIENTRY glUniform1fv(GLint location, GLsizei count, const GLfloat *v)
{ es3_store_fv(location, 1, count, v); }
GL_APICALL void GL_APIENTRY glUniform1iv(GLint location, GLsizei count, const GLint *v)
{ es3_store_iv(location, 1, count, v); }
GL_APICALL void GL_APIENTRY glUniform2fv(GLint location, GLsizei count, const GLfloat *v)
{ es3_store_fv(location, 2, count, v); }
GL_APICALL void GL_APIENTRY glUniform2iv(GLint location, GLsizei count, const GLint *v)
{ es3_store_iv(location, 2, count, v); }
GL_APICALL void GL_APIENTRY glUniform3fv(GLint location, GLsizei count, const GLfloat *v)
{ es3_store_fv(location, 3, count, v); }
GL_APICALL void GL_APIENTRY glUniform3iv(GLint location, GLsizei count, const GLint *v)
{ es3_store_iv(location, 3, count, v); }
GL_APICALL void GL_APIENTRY glUniform4iv(GLint location, GLsizei count, const GLint *v)
{ if(v && count > 0) glUniform4i(location, v[0], v[1], v[2], v[3]); }
GL_APICALL void GL_APIENTRY glUniform1ui(GLint location, GLuint v0)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = (GLint) v0;
}
GL_APICALL void GL_APIENTRY glUniform2ui(GLint location, GLuint v0, GLuint v1)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = (GLint) v0; u->i[1] = (GLint) v1;
}
GL_APICALL void GL_APIENTRY glUniform3ui(GLint location, GLuint v0, GLuint v1, GLuint v2)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = (GLint) v0; u->i[1] = (GLint) v1; u->i[2] = (GLint) v2;
}
GL_APICALL void GL_APIENTRY glUniform4ui(GLint location, GLuint v0, GLuint v1, GLuint v2, GLuint v3)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = (GLint) v0; u->i[1] = (GLint) v1; u->i[2] = (GLint) v2; u->i[3] = (GLint) v3;
}
GL_APICALL void GL_APIENTRY glUniform1uiv(GLint location, GLsizei count, const GLuint *v)
{ if(v && count > 0) glUniform1ui(location, v[0]); }
GL_APICALL void GL_APIENTRY glUniform2uiv(GLint location, GLsizei count, const GLuint *v)
{ if(v && count > 0) glUniform2ui(location, v[0], v[1]); }
GL_APICALL void GL_APIENTRY glUniform3uiv(GLint location, GLsizei count, const GLuint *v)
{ if(v && count > 0) glUniform3ui(location, v[0], v[1], v[2]); }
GL_APICALL void GL_APIENTRY glUniform4uiv(GLint location, GLsizei count, const GLuint *v)
{ if(v && count > 0) glUniform4ui(location, v[0], v[1], v[2], v[3]); }
GL_APICALL void GL_APIENTRY glUniform2i(GLint location, GLint v0, GLint v1)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = v0; u->i[1] = v1;
}
GL_APICALL void GL_APIENTRY glUniform3i(GLint location, GLint v0, GLint v1, GLint v2)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = v0; u->i[1] = v1; u->i[2] = v2;
}
GL_APICALL void GL_APIENTRY glUniform4i(GLint location, GLint v0, GLint v1, GLint v2, GLint v3)
{
    ZUniform *u = uniform_at(location);
    if(!u) return;
    u->i[0] = v0; u->i[1] = v1; u->i[2] = v2; u->i[3] = v3;
}
GL_APICALL void GL_APIENTRY glGetUniformuiv(GLuint program_id, GLint location, GLuint *params)
{
    if(!params) return;
    if(location < 0) { set_error(GL_INVALID_OPERATION); return; }
    auto it = g_ctx.programs.find(program_id);
    if(it == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return; }
    for(const auto &u : it->second.uniforms)
        if(u.location == location) { for(int i = 0; i < 4; ++i) params[i] = (GLuint) u.i[i]; return; }
    set_error(GL_INVALID_OPERATION);
}

/* 矩阵：rows/cols 来自 GLSL 声明（Matrix2x3 = 2 列 3 行）。
 * 列主序时元素 (r,c) = v[c*rows + r]；transpose 时按行主序读。 */
static void es3_set_matrix(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v, int rows, int cols)
{
    ZUniform *u = uniform_at(location);
    if(!u || !v || count <= 0) return;
    for(int c = 0; c < cols; ++c)
        for(int r = 0; r < rows; ++r)
            u->m[c * 4 + r] = transpose ? v[r * cols + c] : v[c * rows + r];
}
GL_APICALL void GL_APIENTRY glUniformMatrix2fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 2, 2); }
GL_APICALL void GL_APIENTRY glUniformMatrix2x3fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 3, 2); }
GL_APICALL void GL_APIENTRY glUniformMatrix2x4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 4, 2); }
GL_APICALL void GL_APIENTRY glUniformMatrix3fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 3, 3); }
GL_APICALL void GL_APIENTRY glUniformMatrix3x2fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 2, 3); }
GL_APICALL void GL_APIENTRY glUniformMatrix3x4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 4, 3); }
GL_APICALL void GL_APIENTRY glUniformMatrix4x2fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 2, 4); }
GL_APICALL void GL_APIENTRY glUniformMatrix4x3fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *v)
{ es3_set_matrix(location, count, transpose, v, 3, 4); }

/* ProgramUniform 全族：临时切换 current_program，复用同一套 setter */
static GLuint es3_push_program(GLuint id)
{
    GLuint old = g_ctx.current_program;
    if(g_ctx.programs.find(id) == g_ctx.programs.end()) { set_error(GL_INVALID_VALUE); return old; }
    g_ctx.current_program = id;
    return old;
}
#define ES3_PROGRAM_UNIFORM(ret, name, args, call) \
GL_APICALL ret GL_APIENTRY name args { GLuint old_ = es3_push_program(program); call; g_ctx.current_program = old_; }

ES3_PROGRAM_UNIFORM(void, glProgramUniform1f, (GLuint program, GLint location, GLfloat v0), glUniform1f(location, v0))
ES3_PROGRAM_UNIFORM(void, glProgramUniform1fv, (GLuint program, GLint location, GLsizei count, const GLfloat *v), glUniform1fv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform1i, (GLuint program, GLint location, GLint v0), glUniform1i(location, v0))
ES3_PROGRAM_UNIFORM(void, glProgramUniform1iv, (GLuint program, GLint location, GLsizei count, const GLint *v), glUniform1iv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform1ui, (GLuint program, GLint location, GLuint v0), glUniform1ui(location, v0))
ES3_PROGRAM_UNIFORM(void, glProgramUniform1uiv, (GLuint program, GLint location, GLsizei count, const GLuint *v), glUniform1uiv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform2f, (GLuint program, GLint location, GLfloat v0, GLfloat v1), glUniform2f(location, v0, v1))
ES3_PROGRAM_UNIFORM(void, glProgramUniform2fv, (GLuint program, GLint location, GLsizei count, const GLfloat *v), glUniform2fv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform2i, (GLuint program, GLint location, GLint v0, GLint v1), glUniform2i(location, v0, v1))
ES3_PROGRAM_UNIFORM(void, glProgramUniform2iv, (GLuint program, GLint location, GLsizei count, const GLint *v), glUniform2iv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform2ui, (GLuint program, GLint location, GLuint v0, GLuint v1), glUniform2ui(location, v0, v1))
ES3_PROGRAM_UNIFORM(void, glProgramUniform2uiv, (GLuint program, GLint location, GLsizei count, const GLuint *v), glUniform2uiv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform3f, (GLuint program, GLint location, GLfloat v0, GLfloat v1, GLfloat v2), glUniform3f(location, v0, v1, v2))
ES3_PROGRAM_UNIFORM(void, glProgramUniform3fv, (GLuint program, GLint location, GLsizei count, const GLfloat *v), glUniform3fv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform3i, (GLuint program, GLint location, GLint v0, GLint v1, GLint v2), glUniform3i(location, v0, v1, v2))
ES3_PROGRAM_UNIFORM(void, glProgramUniform3iv, (GLuint program, GLint location, GLsizei count, const GLint *v), glUniform3iv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform3ui, (GLuint program, GLint location, GLuint v0, GLuint v1, GLuint v2), glUniform3ui(location, v0, v1, v2))
ES3_PROGRAM_UNIFORM(void, glProgramUniform3uiv, (GLuint program, GLint location, GLsizei count, const GLuint *v), glUniform3uiv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform4f, (GLuint program, GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3), glUniform4f(location, v0, v1, v2, v3))
ES3_PROGRAM_UNIFORM(void, glProgramUniform4fv, (GLuint program, GLint location, GLsizei count, const GLfloat *v), glUniform4fv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform4i, (GLuint program, GLint location, GLint v0, GLint v1, GLint v2, GLint v3), glUniform4i(location, v0, v1, v2, v3))
ES3_PROGRAM_UNIFORM(void, glProgramUniform4iv, (GLuint program, GLint location, GLsizei count, const GLint *v), glUniform4iv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniform4ui, (GLuint program, GLint location, GLuint v0, GLuint v1, GLuint v2, GLuint v3), glUniform4ui(location, v0, v1, v2, v3))
ES3_PROGRAM_UNIFORM(void, glProgramUniform4uiv, (GLuint program, GLint location, GLsizei count, const GLuint *v), glUniform4uiv(location, count, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix2fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix2fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix2x3fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix2x3fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix2x4fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix2x4fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix3fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix3fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix3x2fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix3x2fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix3x4fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix3x4fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix4fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix4fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix4x2fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix4x2fv(location, count, t, v))
ES3_PROGRAM_UNIFORM(void, glProgramUniformMatrix4x3fv, (GLuint program, GLint location, GLsizei count, GLboolean t, const GLfloat *v), glUniformMatrix4x3fv(location, count, t, v))
#undef ES3_PROGRAM_UNIFORM

/* ===========================================================================
 * GLES 3.x 语义补齐 —— 第二批
 *
 * 这一批专挑"桩会让调用方以为成功、但画面/顶点数据其实没生效"的入口：
 *   1) 常量顶点属性（glVertexAttrib1f..4fv）—— 关掉数组改用常量是 ES3 的日常写法
 *   2) 采样器对象（glGenSamplers..glGetSamplerParameterfv）—— WebGL2 里过滤/环绕
 *      参数经常挂在 sampler 上而不是纹理上，桩等于参数消失
 *   3) 从帧缓冲拷进纹理（glCopyTexImage2D / glCopyTexSubImage2D）
 *   4) 查询类：glGetFragDataLocation / glReadnPixels / glGetnUniform{f,i,ui}v
 *   5) glProgramParameteri 的"可分离程序"标记（记录，允许 link 时不要求两阶段齐全）
 *
 * 仍然留桩的都是本引擎确实做不了的硬特性：计算着色器、program pipeline、
 * 纹理缓冲、变换反馈的栅格化、压缩纹理解码、debug 回调。它们该报错而不是假成功，
 * 见文件末尾 gles_stubs.inc 的说明。
 * =========================================================================*/

/* ---------------- 1) 常量顶点属性 ---------------- */

static ZAttrib *es3_const_attrib(GLuint index)
{
    /* 越界的 index 按 ES 规范报 INVALID_VALUE */
    if(index >= 16u) { set_error(GL_INVALID_VALUE); return nullptr; }
    return &vao().attribs[index];
}

GL_APICALL void GL_APIENTRY glVertexAttrib1f(GLuint index, GLfloat x)
{
    ZAttrib *a = es3_const_attrib(index);
    if(!a) return;
    a->cval[0] = x; a->cval[1] = 0.0f; a->cval[2] = 0.0f; a->cval[3] = 1.0f;
}
GL_APICALL void GL_APIENTRY glVertexAttrib1fv(GLuint index, const GLfloat *v)
{
    if(!v) return;
    glVertexAttrib1f(index, v[0]);
}
GL_APICALL void GL_APIENTRY glVertexAttrib2f(GLuint index, GLfloat x, GLfloat y)
{
    ZAttrib *a = es3_const_attrib(index);
    if(!a) return;
    a->cval[0] = x; a->cval[1] = y; a->cval[2] = 0.0f; a->cval[3] = 1.0f;
}
GL_APICALL void GL_APIENTRY glVertexAttrib2fv(GLuint index, const GLfloat *v)
{
    if(!v) return;
    glVertexAttrib2f(index, v[0], v[1]);
}
GL_APICALL void GL_APIENTRY glVertexAttrib3f(GLuint index, GLfloat x, GLfloat y, GLfloat z)
{
    ZAttrib *a = es3_const_attrib(index);
    if(!a) return;
    a->cval[0] = x; a->cval[1] = y; a->cval[2] = z; a->cval[3] = 1.0f;
}
GL_APICALL void GL_APIENTRY glVertexAttrib3fv(GLuint index, const GLfloat *v)
{
    if(!v) return;
    glVertexAttrib3f(index, v[0], v[1], v[2]);
}
GL_APICALL void GL_APIENTRY glVertexAttrib4f(GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    ZAttrib *a = es3_const_attrib(index);
    if(!a) return;
    a->cval[0] = x; a->cval[1] = y; a->cval[2] = z; a->cval[3] = w;
}
GL_APICALL void GL_APIENTRY glVertexAttrib4fv(GLuint index, const GLfloat *v)
{
    if(!v) return;
    glVertexAttrib4f(index, v[0], v[1], v[2], v[3]);
}
/* 整型常量属性：ES3 只给了 I4i / I4ui 这一族，按 float 存下来即可（着色器侧
 * 现在都按 float 统一读，整数变化的语义等通用着色路径接入后再细化）。 */
GL_APICALL void GL_APIENTRY glVertexAttribI4i(GLuint index, GLint x, GLint y, GLint z, GLint w)
{
    glVertexAttrib4f(index, (GLfloat) x, (GLfloat) y, (GLfloat) z, (GLfloat) w);
}
GL_APICALL void GL_APIENTRY glVertexAttribI4iv(GLuint index, const GLint *v)
{
    if(!v) return;
    glVertexAttribI4i(index, v[0], v[1], v[2], v[3]);
}
GL_APICALL void GL_APIENTRY glVertexAttribI4ui(GLuint index, GLuint x, GLuint y, GLuint z, GLuint w)
{
    glVertexAttrib4f(index, (GLfloat) x, (GLfloat) y, (GLfloat) z, (GLfloat) w);
}
GL_APICALL void GL_APIENTRY glVertexAttribI4uiv(GLuint index, const GLuint *v)
{
    if(!v) return;
    glVertexAttribI4ui(index, v[0], v[1], v[2], v[3]);
}

/* ---------------- 2) 采样器对象 ----------------
 * 状态（Es3Sampler / g_samplers / g_sampler_unit / g_next_sampler / es3_apply_sampler）
 * 定义在文件前部，和 read_attrib 放一起，因为 glBindTexture 也要调用它。 */

GL_APICALL void GL_APIENTRY glGenSamplers(GLsizei count, GLuint *samplers)
{
    if(!samplers || count < 0) return;
    for(GLsizei i = 0; i < count; ++i)
    {
        GLuint id = g_next_sampler++;
        g_samplers[id] = Es3Sampler();
        samplers[i] = id;
    }
}
GL_APICALL void GL_APIENTRY glDeleteSamplers(GLsizei count, const GLuint *samplers)
{
    if(!samplers) return;
    for(GLsizei i = 0; i < count; ++i)
    {
        g_samplers.erase(samplers[i]);
        for(int u = 0; u < 8; ++u)
            if(g_sampler_unit[u] == samplers[i]) g_sampler_unit[u] = 0;
    }
}
GL_APICALL GLboolean GL_APIENTRY glIsSampler(GLuint sampler)
{
    return g_samplers.find(sampler) != g_samplers.end() ? GL_TRUE : GL_FALSE;
}
GL_APICALL void GL_APIENTRY glBindSampler(GLuint unit, GLuint sampler)
{
    if(unit >= 8u) { set_error(GL_INVALID_VALUE); return; }
    if(sampler && g_samplers.find(sampler) == g_samplers.end())
    {
        set_error(GL_INVALID_OPERATION);
        return;
    }
    g_sampler_unit[unit] = sampler;
    es3_apply_sampler(unit);
}
static Es3Sampler *es3_sampler(GLuint id)
{
    auto it = g_samplers.find(id);
    if(it == g_samplers.end()) { set_error(GL_INVALID_OPERATION); return nullptr; }
    return &it->second;
}
/* 采样器参数只认过滤与环绕这四项；比较模式之类先记录忽略 */
static void es3_sampler_param(GLuint id, GLenum pname, GLint value)
{
    Es3Sampler *s = es3_sampler(id);
    if(!s) return;
    switch(pname)
    {
    case GL_TEXTURE_MIN_FILTER: s->min_filter = value; break;
    case GL_TEXTURE_MAG_FILTER: s->mag_filter = value; break;
    case GL_TEXTURE_WRAP_S:     s->wrap_s = value; break;
    case GL_TEXTURE_WRAP_T:     s->wrap_t = value; break;
    case 0x8072 /* GL_TEXTURE_WRAP_R */: break;
    case 0x884D /* GL_TEXTURE_COMPARE_MODE */: break;
    case 0x884E /* GL_TEXTURE_COMPARE_FUNC */: break;
    default: break;
    }
    for(int u = 0; u < 8; ++u)
        if(g_sampler_unit[u] == id) es3_apply_sampler((GLuint) u);
}
GL_APICALL void GL_APIENTRY glSamplerParameteri(GLuint sampler, GLenum pname, GLint param)
{ es3_sampler_param(sampler, pname, param); }
GL_APICALL void GL_APIENTRY glSamplerParameterf(GLuint sampler, GLenum pname, GLfloat param)
{ es3_sampler_param(sampler, pname, (GLint) param); }
GL_APICALL void GL_APIENTRY glSamplerParameteriv(GLuint sampler, GLenum pname, const GLint *params)
{ if(params) es3_sampler_param(sampler, pname, params[0]); }
GL_APICALL void GL_APIENTRY glSamplerParameterfv(GLuint sampler, GLenum pname, const GLfloat *params)
{ if(params) es3_sampler_param(sampler, pname, (GLint) params[0]); }
/* 整数参数形式（ES3.1）：ZCat 的 filter/wrap 本身就是枚举整数，直接转发同一份状态 */
GL_APICALL void GL_APIENTRY glSamplerParameterIiv(GLuint sampler, GLenum pname, const GLint *params)
{ if(params) es3_sampler_param(sampler, pname, params[0]); }
GL_APICALL void GL_APIENTRY glSamplerParameterIuiv(GLuint sampler, GLenum pname, const GLuint *params)
{ if(params) es3_sampler_param(sampler, pname, (GLint) params[0]); }
GL_APICALL void GL_APIENTRY glGetSamplerParameterIiv(GLuint sampler, GLenum pname, GLint *params)
{ glGetSamplerParameteriv(sampler, pname, params); }
GL_APICALL void GL_APIENTRY glGetSamplerParameterIuiv(GLuint sampler, GLenum pname, GLuint *params)
{
    if(!params) return;
    GLint v = 0;
    glGetSamplerParameteriv(sampler, pname, &v);
    params[0] = (GLuint) v;
}
GL_APICALL void GL_APIENTRY glGetSamplerParameteriv(GLuint sampler, GLenum pname, GLint *params)
{
    if(!params) return;
    Es3Sampler *s = es3_sampler(sampler);
    if(!s) return;
    switch(pname)
    {
    case GL_TEXTURE_MIN_FILTER: params[0] = s->min_filter; break;
    case GL_TEXTURE_MAG_FILTER: params[0] = s->mag_filter; break;
    case GL_TEXTURE_WRAP_S:     params[0] = s->wrap_s; break;
    case GL_TEXTURE_WRAP_T:     params[0] = s->wrap_t; break;
    default: params[0] = 0; set_error(GL_INVALID_ENUM); break;
    }
}
GL_APICALL void GL_APIENTRY glGetSamplerParameterfv(GLuint sampler, GLenum pname, GLfloat *params)
{
    if(!params) return;
    GLint v = 0;
    glGetSamplerParameteriv(sampler, pname, &v);
    params[0] = (GLfloat) v;
}

/* ---------------- 3) 帧缓冲拷进纹理 ---------------- */

/* 只支持 RGBA/UNSIGNED_BYTE 与 2D/level 0（引擎内部只有这套像素布局）。
 * 读之前先 flush，保证前面所有 draw 已经落到像素上。 */
static bool es3_read_rgba(GLint x, GLint y, GLsizei w, GLsizei h, std::vector<unsigned char> &out)
{
    if(w <= 0 || h <= 0) return false;
    out.assign((size_t) w * (size_t) h * 4u, 0);
    glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    return true;
}

GL_APICALL void GL_APIENTRY glCopyTexImage2D(GLenum target, GLint level, GLenum internalformat,
                                             GLint x, GLint y, GLsizei width, GLsizei height, GLint border)
{
    if(target != GL_TEXTURE_2D || level < 0 || border != 0)
    {
        set_error(GL_INVALID_ENUM);
        return;
    }
    std::vector<unsigned char> buf;
    if(!es3_read_rgba(x, y, width, height, buf)) { set_error(GL_INVALID_VALUE); return; }
    glTexImage2D(target, level,
                 (internalformat == 0 ? (GLint) GL_RGBA : (GLint) internalformat),
                 width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
}
GL_APICALL void GL_APIENTRY glCopyTexSubImage2D(GLenum target, GLint level,
                                                GLint xoffset, GLint yoffset,
                                                GLint x, GLint y, GLsizei width, GLsizei height)
{
    if(target != GL_TEXTURE_2D || level < 0)
    {
        set_error(GL_INVALID_ENUM);
        return;
    }
    std::vector<unsigned char> buf;
    if(!es3_read_rgba(x, y, width, height, buf)) { set_error(GL_INVALID_VALUE); return; }
    glTexSubImage2D(target, level, xoffset, yoffset, width, height,
                    GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
}
/* 3D 纹理的部分拷贝：ZCat 的 3D 贴图是逐 slice 存放的，zoffset=0 这一层可直接走 2D 子图 */
GL_APICALL void GL_APIENTRY glCopyTexSubImage3D(GLenum target, GLint level,
                                                GLint xoffset, GLint yoffset, GLint zoffset,
                                                GLint x, GLint y, GLsizei width, GLsizei height)
{
    if(target != GL_TEXTURE_3D || level < 0) { set_error(GL_INVALID_ENUM); return; }
    if(zoffset != 0) { set_error(GL_INVALID_OPERATION); return; }
    std::vector<unsigned char> buf;
    if(!es3_read_rgba(x, y, width, height, buf)) { set_error(GL_INVALID_VALUE); return; }
    glTexSubImage3D(target, level, xoffset, yoffset, 0, width, height, 1,
                    GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
}
/* 单采样 framebuffer 没有多样本位置，规范里返回像素中心偏移 0,0 */
GL_APICALL void GL_APIENTRY glGetMultisamplefv(GLenum pname, GLuint index, GLfloat *val)
{
    if(!val) return;
    if(pname != GL_SAMPLE_POSITION) { set_error(GL_INVALID_ENUM); return; }
    if(index >= 1) { set_error(GL_INVALID_VALUE); return; }
    val[0] = 0.0f;
    val[1] = 0.0f;
}

/* ---------------- 4) 查询类 ---------------- */

GL_APICALL GLint GL_APIENTRY glGetFragDataLocation(GLuint program, const char *name)
{
    if(!name) return -1;
    auto pit = g_ctx.programs.find(program);
    if(pit == g_ctx.programs.end()) { set_error(GL_INVALID_OPERATION); return -1; }
    /* 链接时缓存的名字优先（源码在 glDeleteShader 之后通常已不可读） */
    if(!pit->second.frag_out.empty())
        return std::strcmp(pit->second.frag_out.c_str(), name) == 0 ? 0 : -1;
    std::string src;
    for(GLuint id : pit->second.shaders)
    {
        auto sit = g_ctx.shaders.find(id);
        if(sit == g_ctx.shaders.end()) continue;
        if(sit->second.type == GL_FRAGMENT_SHADER) src += sit->second.source;
    }
    if(src.empty()) return -1;
    /* 单颜色附件：只要片元着色器里声明了这个 out 变量，位置就是 0 */
    for(size_t p = src.find("out ");
         p != std::string::npos;
         p = src.find("out ", p + 1))
    {
        size_t q = p + 4;
        while(q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        size_t e = q;
        while(e < src.size() && (std::isalnum((unsigned char) src[e]) || src[e] == '_')) ++e;
        if(src.compare(q, e - q, name) == 0) return 0;
    }
    return -1;
}
GL_APICALL void GL_APIENTRY glReadnPixels(GLint x, GLint y, GLsizei width, GLsizei height,
                                          GLenum format, GLenum type, GLsizei bufSize, void *data)
{
    if(!data) return;
    GLsizei need = width * height * 4;
    if(bufSize < need) { set_error(GL_INVALID_OPERATION); return; }
    glReadPixels(x, y, width, height, format, type, data);
}
GL_APICALL void GL_APIENTRY glGetnUniformfv(GLuint program, GLint location, GLsizei bufSize, GLfloat *params)
{
    (void) bufSize;
    glGetUniformfv(program, location, params);
}
GL_APICALL void GL_APIENTRY glGetnUniformiv(GLuint program, GLint location, GLsizei bufSize, GLint *params)
{
    (void) bufSize;
    glGetUniformiv(program, location, params);
}
GL_APICALL void GL_APIENTRY glGetnUniformuiv(GLuint program, GLint location, GLsizei bufSize, GLuint *params)
{
    (void) bufSize;
    glGetUniformuiv(program, location, params);
}

/* ---------------- 5) 可分离程序标记 ---------------- */

/* WebGL2 里基本只有 transform feedback 与 separable program 会用到。这里只记录
 * 标记：真正影响的是 glLinkProgram 的"允许单阶段"判断，已在 glCreateShaderProgramv
 * 里按单阶段放行；把标记存下来是为了查询如实、并让 dump 里能看到调用方的意图。 */
GL_APICALL void GL_APIENTRY glProgramParameteri(GLuint program, GLenum pname, GLint value)
{
    if(g_ctx.programs.find(program) == g_ctx.programs.end())
    {
        set_error(GL_INVALID_OPERATION);
        return;
    }
    switch(pname)
    {
    case GL_PROGRAM_SEPARABLE:            g_ctx.programs[program].separable = value ? 1 : 0; break;
    case GL_PROGRAM_BINARY_RETRIEVABLE_HINT: break;
    default: set_error(GL_INVALID_ENUM); break;
    }
}

#include "gles_stubs.inc"

} // extern "C"


