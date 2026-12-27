#include "crt.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "gl.h"
#include <stdexcept>

// ---------------------------------------------------------------------------
// Phosphor data: HP Application Note 115 (1970). Chromaticities are the "ICI
// coordinates" printed on figs 3-2..3-29. Decay parts are sums of exponentials
// fitted to the persistence curves, with table 3-1 as anchor points. Because
// those curves start from steady excitation, the fitted amplitudes are energy
// shares. Y follows the brightness ratios of table 3-2, square-rooted so that
// changing phosphor doesn't mean re-setting INTENSITY; phosphors that table
// leaves out (P4 at a like voltage, P7, P12, P33, P39) are estimates.
// ---------------------------------------------------------------------------
const Phosphor kPhosphors[] = {
    {"P31 GREEN", "38 µs to 10%   general purpose",
     {{.859f, 10.3e-6f, .193f, .420f, 1.0f}, {.130f, 67.9e-6f, .193f, .420f, 1.0f}, {.011f, 488e-6f, .245f, .523f, 1.0f}},
     .245f, .523f, .1f},
    {"P1 GREEN", "24 ms to 10%   the classic",
     {{1, 10.5e-3f, .218f, .712f, .83f}, {0, 1, .218f, .712f, .83f}, {0, 1, .218f, .712f, .83f}}, 0, 0, 1},
    {"P7 RADAR", "0.3 s to 10%   blue flash, yellow trail",
     {{1, 30e-6f, .151f, .032f, .05f}, {.876f, 55.3e-3f, .357f, .537f, .75f}, {.124f, 1.077f, .357f, .537f, .75f}}, 0, 0, 1},
    {"P11 BLUE", "80 µs to 10%   photographic",
     {{.476f, 14.7e-6f, .139f, .148f, .53f}, {.429f, 61.5e-6f, .139f, .148f, .53f}, {.095f, 417e-6f, .139f, .148f, .53f}}, 0, 0, 1},
    {"P39 GREEN", "150 ms to 10%   low flicker",
     {{.570f, 12.5e-3f, .223f, .698f, .75f}, {.314f, 65.4e-3f, .223f, .698f, .75f}, {.116f, .294f, .223f, .698f, .75f}}, 0, 0, 1},
    {"P12 ORANGE", "0.21 s to 10%   radar",
     {{1, .0899f, .605f, .394f, .5f}, {0, 1, .605f, .394f, .5f}, {0, 1, .605f, .394f, .5f}}, 0, 0, 4},
    {"P33 ORANGE", "2.2 s to 10%   burns very easily",
     {{.858f, .404f, .559f, .440f, .5f}, {.142f, 5.65f, .559f, .440f, .5f}, {0, 1, .559f, .440f, .5f}}, 0, 0, 12},
    {"P4 WHITE", "60 µs to 10%   television",
     {{.860f, 1.9e-6f, .270f, .300f, .75f}, {.140f, 178e-6f, .270f, .300f, .75f}, {0, 1, .270f, .300f, .75f}}, 0, 0, 1},
};
const int kPhosphorCount = sizeof kPhosphors / sizeof *kPhosphors;
const char* const kTubeNames[] = {"CROSSED PLATES", "GUNDERT PLATES", "LAW BOX"};
const char* const kFilterNames[] = {"NONE", "AMBER", "BLUE", "GREEN", "POLARIZER"};
const float kFilterColors[][3] = {{1, 1, 1}, {1, .62f, .05f}, {.12f, .30f, 1}, {.15f, .95f, .22f}, {.38f, .38f, .38f}};

// ---------------------------------------------------------------------------
const char* const kFullscreenVs = R"(#version 410 core
out vec2 uv;
void main(){ uv = vec2((gl_VertexID<<1)&2, gl_VertexID&2); gl_Position = vec4(uv*2.-1.,0.,1.); }
)";

// One instance per beam segment. The spot is an elliptical Gaussian whose shape
// comes from a 2x2 focal-error matrix D: anything that pulls the beam's focal
// plane off the screen adds to D, and the spot covariance is s0^2*I + D*D.
// The segment is drawn in "whitened" space, where that ellipse is a unit circle
// and the energy left by a moving Gaussian has a closed form.
static const char* kBeamVs = R"(#version 410 core
layout(location=0) in vec4 A;   // x, y (div), age (s), current
layout(location=1) in vec4 B;
uniform vec2 half_;
uniform float s0, focusErr, astigErr, dt, pixel;
uniform vec4 defl;      // radial, x-plate, y-plate, fringe-interaction
uniform vec3 single_;   // astigmatism, trapezium, on/off
uniform float barrel;
uniform mat2 rot;
uniform vec3 invTau;
out vec2 q;
flat out float len;
flat out vec4 energy;

vec2 plates(vec2 p){
  vec2 n = p/4.;
  p *= 1. + barrel*dot(n,n);
  p.x *= 1. + single_.y*n.y*single_.z;    // unsymmetrical drive: trapezium
  return rot*p;
}
void main(){
  vec2 a = plates(A.xy), b = plates(B.xy), n = .125*(A.xy+B.xy);
  float r2 = min(dot(n,n), 4.);
  // Uncorrected plates stretch the spot along the direction of deflection.
  mat2 D = mat2(focusErr+astigErr, 0., 0., focusErr-astigErr);
  D += defl.x*mat2(n.x*n.x, n.x*n.y, n.x*n.y, n.y*n.y);
  D += mat2(defl.y*n.x*n.x, defl.w*n.x*n.y, defl.w*n.x*n.y, defl.z*n.y*n.y);
  // One plate grounded: the positive plate squeezes it across the deflection.
  D += single_.x*single_.z*r2*mat2(n.y*n.y, -n.x*n.y, -n.x*n.y, n.x*n.x)/max(r2,1e-4);
  mat2 S2 = D*D + mat2(s0*s0+pixel*pixel, 0., 0., s0*s0+pixel*pixel);
  float det = sqrt(determinant(S2));
  mat2 S = (S2 + mat2(det,0.,0.,det))/sqrt(S2[0][0]+S2[1][1]+2.*det);
  mat2 W = inverse(S);
  vec2 wa = W*a, d = W*b - wa;
  len = length(d);
  vec2 u = len > 1e-5 ? d/len : vec2(1,0), v = vec2(-u.y,u.x);
  const float R = 4.5;
  vec2 c = vec2(gl_VertexID&1, gl_VertexID>>1);
  q = vec2(mix(-R, len+R, c.x), mix(-R, R, c.y));
  gl_Position = vec4((S*(wa + u*q.x + v*q.y))/half_, 0., 1.);
  float age = .5*(A.z+B.z);
  float e = B.w*dt/det;
  energy = e*vec4(1., exp(-age*invTau));
  if (e <= 0.) gl_Position = vec4(2.,2.,2.,1.);
}
)";
static const char* kBeamFs = R"(#version 410 core
in vec2 q;
flat in float len;
flat in vec4 energy;
out vec4 o;
float cdf(float x){          // normal CDF, |error| < 1e-5
  float t = 1./(1.+.33267*abs(x));
  float p = 1. - .39894228*exp(-.5*x*x)*t*(.4361836+t*(-.1201676+t*.9372980));
  return x < 0. ? 1.-p : p;
}
void main(){
  float along;
  if (len < .25) { float u = q.x-.5*len; along = .39894228*exp(-.5*u*u); }
  else along = max(cdf(q.x)-cdf(q.x-len), 0.)/len;
  o = energy*(along*.39894228*exp(-.5*q.y*q.y));
}
)";

// Exact per-frame integration of the decay: each part emits
// stored*(1-exp(-dt/tau)) plus whatever the new energy has given off since it
// landed, so the picture doesn't depend on the frame rate.
static const char* kEmitFs = R"(#version 410 core
layout(location=0) out vec4 light;
layout(location=1) out vec4 state;
layout(location=2) out float dose;
uniform sampler2D deposit, prev, burned;
uniform vec3 share, keep;
uniform vec3 col[3];
uniform vec3 colLow;
uniform float shift, dt, persist, burnRate, fade;
uniform int store;
void main(){
  ivec2 p = ivec2(gl_FragCoord.xy);
  vec4 e = texelFetch(deposit,p,0), s = texelFetch(prev,p,0);
  float b = texelFetch(burned,p,0).r;
  vec3 out_ = (s.rgb*(1.-keep) + share*max(e.rrr-e.gba,0.))/dt;
  state.rgb = s.rgb*keep + share*e.gba;
  float total = e.r/dt;
  vec3 c = out_.x*col[0] + out_.y*col[1] + out_.z*col[2];
  float L = out_.x+out_.y+out_.z;
  if (shift > 0.) c = L*mix(colLow, col[0], smoothstep(.15, 3., L));
  c /= 1. + L/40.;                         // efficiency falls at high current density
  // Storage mesh: secondary emission charges the written area positive, flood
  // electrons pass there, and the charge is erased at the persistence rate.
  float qs = s.a;
  vec3 stored = shift > 0. ? colLow : share.x*col[0]+share.y*col[1]+share.z*col[2];
  if (store > 0) {
    // Bistable target: flood electrons pull each spot back to unwritten, unless the beam
    // charges it past first crossover, when they push it to written and hold it there.
    float grain = fract(sin(dot(vec2(p),vec2(12.9898,78.233)))*43758.5453);
    qs += e.r*45.;
    qs = qs > .4+.2*grain ? 1. : qs*exp(-dt/.05);
    c += (.45*step(1.,qs) + .012*grain)*stored;
  } else if (persist > 0.) {
    qs = 1.-(1.-qs)*exp(-e.r*45.);
    qs *= exp(-dt/persist);
    c += (.75*qs*qs + fade)*stored;
  } else qs = 0.;
  state.a = qs;
  dose = b + burnRate*max(total-12.,0.)*dt;
  float eff = exp(-dose);
  light = vec4(c*eff, eff);
}
)";

static const char* kDownFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t;
void main(){
  vec2 p = 1./vec2(textureSize(t,0));
  vec3 c = texture(t,uv).rgb*.25;
  c += .125*(texture(t,uv+p*vec2(1,1)).rgb+texture(t,uv+p*vec2(-1,1)).rgb+texture(t,uv+p*vec2(1,-1)).rgb+texture(t,uv-p).rgb);
  c += .0625*(texture(t,uv+p*vec2(2,0)).rgb+texture(t,uv-p*vec2(2,0)).rgb+texture(t,uv+p*vec2(0,2)).rgb+texture(t,uv-p*vec2(0,2)).rgb);
  o = vec4(c,1);
}
)";
static const char* kUpFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t; uniform float w;
void main(){
  vec2 p = 1./vec2(textureSize(t,0));
  vec3 c = vec3(0);
  for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++)
    c += texture(t,uv+p*vec2(x,y)).rgb*float((2-abs(x))*(2-abs(y)));
  o = vec4(c/16.*w,1);
}
)";
static const char* kCopyFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t; uniform float w;
void main(){ o = texture(t,uv)*w; }
)";

static const char* kInkFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D caption; uniform vec2 ratio; uniform vec3 ink; uniform float lod;
void main(){ o = vec4(ink*textureLod(caption, .5+vec2(.5,-.5)*(uv*2.-1.)*ratio, lod).r, 0); }
)";

static const char* kGlassFs = R"(#version 410 core
in vec2 uv; out vec4 o;
uniform sampler2D light, glow, caption;
uniform float halo, scale, room, bright, print, cursor;
uniform vec3 ink;
uniform vec3 filt;
uniform vec2 half_, grid, size;
uniform float polar, curve, fit;
// Faceplate: two spherical surfaces of curvature k through z = 0 and z = -THICK, eye at z = EYE.
const float EYE = 18., THICK = .6, GLASS = 1.52;
float hit(vec3 o, vec3 d, float k){              // distance to k|x|^2 + 2z = 0; exact for k = 0
  float B = k*dot(o,d)+d.z, C = k*dot(o,o)+2.*o.z, q = B*B-k*C;
  return q < 0. ? -1. : C/(sqrt(q)-B);
}
float box(vec2 p, vec2 b, float r){ vec2 q = abs(p)-b+r; return length(max(q,0.))+min(max(q.x,q.y),0.)-r; }
float ln(float d, float w, float px){ return clamp((w-abs(d))/px+.5, 0., 1.); }
float graticule(vec2 p, float px){
  float w = .008, g = 0.;
  if (abs(p.x) < grid.x+w && abs(p.y) < grid.y+w) {
    vec2 d = p-round(p);
    g = max(ln(d.x,w,px), ln(d.y,w,px))*.62;
    vec2 s = p-round(p*5.)/5.;                       // 0.2-div ticks on the centre axes
    if (abs(p.y) < .09) g = max(g, ln(s.x,w,px));
    if (abs(p.x) < .09) g = max(g, ln(s.y,w,px));
    g = max(g, max(ln(p.x,w*1.2,px), ln(p.y,w*1.2,px))*.9);
  }
  return g;
}
void main(){
  vec2 face = grid*1.07;               // glass is a bit larger than the scale
  vec2 p = (uv*2.-1.)*face;
  float px = 2.*face.y/size.y, thru = 1., shine = 0.;
  if (curve > 0.) {
    vec3 o = vec3(0,0,EYE), d = normalize(vec3(p*fit,0)-o);
    float t = hit(o, d, curve);
    vec3 a = o+d*max(t,0.), n = normalize(vec3(curve*a.xy, curve*a.z+1.));
    vec3 g = refract(d, n, 1./GLASS), b = a+vec3(0,0,THICK);
    p = t < 0. ? vec2(99) : (b+g*hit(b, g, curve)).xy;
    float F = .04+.96*pow(1.-clamp(-dot(d,n),0.,1.), 5.);
    thru = (1.-F)/.96;
    // A window behind the viewer, mirrored in the glass.
    vec3 r = reflect(d, n);
    vec2 w = r.xy/max(r.z,.05)-vec2(-.75,.62);
    vec2 pane = smoothstep(vec2(.02),vec2(.05),abs(w))*smoothstep(vec2(.34,.26),vec2(.28,.20),abs(w));
    shine = pane.x*pane.y*F*step(0.,r.z);
  }
  float edge = box(p, face-.02, .42*min(1., face.y/4.28));
  vec2 tuv = p/half_*.5+.5;
  vec4 L = texture(light, tuv);
  float bnd = step(0.,min(min(tuv.x,1.-tuv.x),min(tuv.y,1.-tuv.y)));
  vec3 c = L.rgb*bnd*(1.-halo*.12) + texture(glow, tuv).rgb*halo*.16;
  float burnt = mix(1., L.a, bnd);
  c *= bright*filt;                                  // trace light crosses the filter once...
  float g = graticule(p, px);
  vec3 body = vec3(.034,.037,.033)*mix(vec3(.55,.42,.3), vec3(1), burnt);
  float vig = 1.-.35*dot(p/face,p/face)*.5;
  c += body*room*vig*filt*filt*polar;           // ...room light crosses it twice
  c *= (1.-.55*g)*thru;
  c += g*scale*scale*vec3(.55,.50,.42)*filt;
  if (print > 0.) {                                  // under the scale, lit from its edge
    vec2 k = textureLod(caption, vec2(.5,.5)+vec2(.5,-.5)*p/face, log2(max(1.,float(textureSize(caption,0).y)/size.y))).rg;
    c += (ink*k.r+.5*cursor*k.g)*filt*thru;
  }
  c += shine*room*4.*vec3(.80,.90,1.)*polar;
  float m = max(c.r,max(c.g,c.b));
  c += max(m-1.,0.)*.10;                             // very bright areas wash out in the eye
  c = 1.-exp(-c);
  c = mix(12.92*c, 1.055*pow(max(c,vec3(1e-6)),vec3(1./2.4))-.055, step(.0031308,c));
  float in_ = clamp(.5-edge/px, 0., 1.);
  // bezel
  vec3 bez = vec3(.052,.055,.060) + .09*smoothstep(.07,0.,abs(edge-.05))*(.5-.5*p.y/face.y);
  c = mix(bez*(.3+.7*sqrt(room)), c, in_);
  float n = fract(sin(dot(gl_FragCoord.xy,vec2(12.9898,78.233)))*43758.5453);
  o = vec4(c+(n-.5)/255., 1);
}
)";

// ---------------------------------------------------------------------------
static unsigned compile(GLenum type, const char* src) {
    unsigned s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    int ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("shader error\n") + log);
    }
    return s;
}

unsigned buildProgram(const char* vs, const char* fs) {
    unsigned p = glCreateProgram(), a = compile(GL_VERTEX_SHADER, vs), b = compile(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, a);
    glAttachShader(p, b);
    glLinkProgram(p);
    int ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("link error\n") + log);
    }
    glDeleteShader(a);
    glDeleteShader(b);
    return p;
}

static int loc(unsigned p, const char* n) { return glGetUniformLocation(p, n); }

struct Rgb { float r, g, b; };
// CIE xyY to linear sRGB; phosphor greens and blues lie outside the gamut, so
// move toward grey at constant luminance just until no channel is negative.
static Rgb xyY(float x, float y, float Y) {
    float X = Y * x / y, Z = Y * (1 - x - y) / y;
    float c[3] = {3.2406f * X - 1.5372f * Y - .4986f * Z, -.9689f * X + 1.8758f * Y + .0415f * Z,
                  .0557f * X - .2040f * Y + 1.0570f * Z};
    float t = 1;
    for (float v : c) if (v < 0) t = std::min(t, Y / (Y - v));
    return {Y + t * (c[0] - Y), Y + t * (c[1] - Y), Y + t * (c[2] - Y)};
}

void beamColor(int phosphor, float rgb[3]) {
    rgb[0] = rgb[1] = rgb[2] = 0;
    for (auto& p : kPhosphors[phosphor].part) {
        Rgb k = xyY(p.x, p.y, p.Y);
        rgb[0] += p.share * k.r; rgb[1] += p.share * k.g; rgb[2] += p.share * k.b;
    }
}

void Crt::init() {
    pBeam_ = buildProgram(kBeamVs, kBeamFs);
    pEmit_ = buildProgram(kFullscreenVs, kEmitFs);
    pDown_ = buildProgram(kFullscreenVs, kDownFs);
    pUp_ = buildProgram(kFullscreenVs, kUpFs);
    pCopy_ = buildProgram(kFullscreenVs, kCopyFs);
    pInk_ = buildProgram(kFullscreenVs, kInkFs);
    pGlass_ = buildProgram(kFullscreenVs, kGlassFs);
    glGenFramebuffers(1, &fbo_);
    glGenVertexArrays(1, &vao_);
    glGenVertexArrays(1, &empty_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    for (unsigned i = 0; i < 2; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, sizeof(Beam), reinterpret_cast<void*>(i * sizeof(Beam)));
        glVertexAttribDivisor(i, 1);
    }
}

void Crt::resize(int w, int h) {
    w = std::max(w, 64);
    h = std::max(h, 64);
    if (w == w_ && h == h_) return;
    w_ = w;
    h_ = h;
    auto make = [](Tex& t, int tw, int th, GLenum fmt, GLenum filter) {
        if (t.id) glDeleteTextures(1, &t.id);
        glGenTextures(1, &t.id);
        glBindTexture(GL_TEXTURE_2D, t.id);
        texStorage(fmt, tw, th);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, int(filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, int(filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        t.w = tw;
        t.h = th;
    };
    make(deposit_, w, h, GL_RGBA16F, GL_NEAREST);
    make(light_, w, h, GL_RGBA16F, GL_LINEAR);
    make(eye_, w, h, GL_RGBA32F, GL_LINEAR);
    make(expo_, w, h, GL_RGBA32F, GL_LINEAR);
    make(mixed_, w, h, GL_RGBA16F, GL_LINEAR);
    for (auto& t : state_) make(t, w, h, GL_RGBA32F, GL_NEAREST);
    for (auto& t : burn_) make(t, w, h, GL_R32F, GL_NEAREST);
    for (auto& t : mip_) glDeleteTextures(1, &t.id);
    mip_.clear();
    for (int mw = w / 2, mh = h / 2; mh >= 12; mw /= 2, mh /= 2) {
        mip_.emplace_back();
        make(mip_.back(), mw, mh, GL_RGBA16F, GL_LINEAR);
    }
    exposing_ = false;
    newTube();
}

static void attach(std::initializer_list<unsigned> tex) {
    GLenum bufs[4];
    unsigned i = 0;
    for (; i < 3; i++)
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D,
                               i < tex.size() ? tex.begin()[i] : 0, 0);
    for (i = 0; i < tex.size(); i++) bufs[i] = GL_COLOR_ATTACHMENT0 + i;
    glDrawBuffers(int(tex.size()), bufs);
}
void Crt::blank(std::initializer_list<unsigned> tex) {
    const float z[4] = {};
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    for (unsigned t : tex) {
        attach({t});
        glClearBufferfv(GL_COLOR, 0, z);
    }
}
void Crt::erase() { blank({state_[0].id, state_[1].id, light_.id, eye_.id}); }
void Crt::newTube() {
    erase();
    blank({burn_[0].id, burn_[1].id});
}

static void bindTex(int unit, unsigned id) {
    glActiveTexture(GL_TEXTURE0 + unsigned(unit));
    glBindTexture(GL_TEXTURE_2D, id);
}

// Geometry errors by tube: barrel, and trapezium with single-ended drive.
static const float kBarrel[3] = {-.012f, -.006f, 0}, kTrap[3] = {.035f, .012f, .030f};

// The same path through the faceplate as in the glass shader: where on the phosphor the
// eye sees something that appears at (x, y) on the flat picture.
static float curvature(float bend) { return .11f * bend; }
static void throughGlass(float k, float fit, float& x, float& y) {
    constexpr float Eye = 18, Thick = .6f, Glass = 1.52f;
    struct V { float x, y, z; };
    auto dot = [](V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto hit = [&](V o, V d) {
        float B = k * dot(o, d) + d.z, C = k * dot(o, o) + 2 * o.z;
        return C / (std::sqrt(std::max(0.f, B * B - k * C)) - B);
    };
    auto unit = [&](V a) { float l = std::sqrt(dot(a, a)); return V{a.x / l, a.y / l, a.z / l}; };
    V o{0, 0, Eye}, d = unit({x * fit, y * fit, -Eye});
    float t = hit(o, d);
    V a{d.x * t, d.y * t, Eye + d.z * t}, n = unit({k * a.x, k * a.y, k * a.z + 1});
    float e = 1 / Glass, c = -dot(d, n), m = e * c - std::sqrt(1 - e * e * (1 - c * c));
    V g{e * d.x + m * n.x, e * d.y + m * n.y, e * d.z + m * n.z}, b{a.x, a.y, a.z + Thick};
    t = hit(b, g);
    x = b.x + g.x * t;
    y = b.y + g.y * t;
}
static float glassFit(float k) {  // zoom that keeps the whole face in the frame
    float best = 0;
    for (int axis = 0; axis < 2; axis++) {
        float edge = (axis ? Crt::HalfH : Crt::HalfW) * 1.07f, f = 1;
        for (int i = 0; i < 12; i++) {
            float x = axis ? 0 : edge, y = axis ? edge : 0;
            throughGlass(k, f, x, y);
            f *= edge / (axis ? y : x);
        }
        best = std::max(best, f);
    }
    return best;
}

void Crt::aim(float u, float v, const CrtSettings& s, float& x, float& y) {
    float gx = (2 * u - 1) * HalfW * 1.07f, gy = (1 - 2 * v) * HalfH * 1.07f;
    if (s.bend > 0) throughGlass(curvature(s.bend), glassFit(curvature(s.bend)), gx, gy);
    float c = std::cos(s.rotation), n = std::sin(s.rotation);
    float tx = c * gx + n * gy, ty = c * gy - n * gx;
    x = tx; y = ty;
    for (int i = 0; i < 6; i++) {  // inverse of plates() in the beam shader
        float b = 1 + kBarrel[s.tube] * (x * x + y * y) / 16;
        float t = s.singleEnded ? 1 + kTrap[s.tube] * y / 4 : 1;
        x = tx / (b * t); y = ty / b;
    }
}

void Crt::step(const std::vector<Beam>& beam, float dt, const CrtSettings& s) {
    dt = std::max(dt, 1e-4f);
    const Phosphor& ph = kPhosphors[s.phosphor];

    // Beam current rises steeply with grid drive. The spot grows with it, first because the
    // crossover it images gets bigger, then by space charge: trace width of the 3 kV T5030
    // against grid drive (Tektronix 062-0852, fig. 8-3), INTENSITY spanning 0..50 V.
    static const float drive[] = {0, 13, 20, 30, 40, 50}, width[] = {.013f, .0135f, .015f, .020f, .032f, .060f};
    float volts = std::clamp(s.intensity, 0.f, 1.f) * 50;
    int seg = 0;
    while (seg < 4 && volts > drive[seg + 1]) seg++;
    float inches = width[seg] * std::pow(width[seg + 1] / width[seg], (volts - drive[seg]) / (drive[seg + 1] - drive[seg]));
    float cur = 9 * std::pow(s.intensity, 2.5f);
    float s0 = inches / .5f / 2.355f * (s.tube == LawBox ? .8f : 1.f);
    float focusErr = (s.focus - .5f) * .5f, astigErr = (s.astig - .5f) * .3f;

    // Steps much smaller than the spot are merged; .07 bounds the deflection terms below.
    float blur = std::max(0.f, std::abs(focusErr) - std::abs(astigErr) - .07f);
    float tol2 = .1f * (s0 * s0 + blur * blur);
    buf_.clear();
    buf_.push_back(last_);
    float cx = 1e9f, cy = 1e9f;
    int run = 0;
    for (const Beam& b : beam) {
        float dx = b.x - cx, dy = b.y - cy;
        if (run > 0 && run < 16 && dx * dx + dy * dy < tol2) {
            float c = buf_.back().current + b.current;
            buf_.back() = b;
            buf_.back().current = c;
            run++;
        } else {
            cx = buf_.back().x; cy = buf_.back().y;
            buf_.push_back(b);
            run = 1;
        }
    }
    if (!beam.empty()) {
        if (!lit_) buf_[0] = beam[0], lit_ = true;  // first light: no streak from nowhere
        else buf_[0].age = beam[0].age;
        last_ = beam.back();
    }

    // --- electron gun and deflection --------------------------------------
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    attach({deposit_.id});
    glViewport(0, 0, w_, h_);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (buf_.size() > 1 && s.intensity > .01f) {
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        size_t bytes = buf_.size() * sizeof(Beam);
        vboCap_ = std::max(vboCap_, bytes);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vboCap_), nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(bytes), buf_.data());
        glUseProgram(pBeam_);
        float radial = 0, px = 0, py = 0, fringe = 0, sa = 0;
        const float barrel = kBarrel[s.tube], trap = kTrap[s.tube];
        switch (s.tube) {
        case CrossedPlates:  // two plate pairs in series, no correction
            radial = .040f; px = .012f; py = -.004f; fringe = .018f; sa = -.030f;
            break;
        case Gundert:        // US 2,834,902: field zones cancel the astigmatism; outlet notch handles single-ended drive
            radial = .004f; fringe = .006f; sa = -.006f;
            break;
        default:             // US 2,179,097: coincident fields, shorter tube, smaller spot; needs symmetric drive
            radial = .006f; sa = -.036f;
        }
        glUniform2f(loc(pBeam_, "half_"), halfW * 1.07f, halfH * 1.07f);
        glUniform1f(loc(pBeam_, "s0"), s0);
        glUniform1f(loc(pBeam_, "pixel"), .5f * 2 * halfH * 1.07f / float(h_));
        glUniform1f(loc(pBeam_, "focusErr"), focusErr);
        glUniform1f(loc(pBeam_, "astigErr"), astigErr);
        glUniform1f(loc(pBeam_, "dt"), dt * cur / float(std::max<size_t>(1, beam.size())));
        glUniform4f(loc(pBeam_, "defl"), radial, px, py, fringe);
        glUniform3f(loc(pBeam_, "single_"), sa, trap, s.singleEnded ? 1.f : 0.f);
        glUniform1f(loc(pBeam_, "barrel"), barrel);
        float c = std::cos(s.rotation), n = std::sin(s.rotation);
        float m[4] = {c, n, -n, c};
        glUniformMatrix2fv(loc(pBeam_, "rot"), 1, GL_FALSE, m);
        glUniform3f(loc(pBeam_, "invTau"), 1 / ph.part[0].tau, 1 / ph.part[1].tau, 1 / ph.part[2].tau);
        glBindVertexArray(vao_);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, int(buf_.size() - 1));
        glDisable(GL_BLEND);
    }

    // --- phosphor -----------------------------------------------------------
    int nxt = cur_ ^ 1;
    attach({light_.id, state_[nxt].id, burn_[nxt].id});
    glUseProgram(pEmit_);
    bindTex(0, deposit_.id);
    bindTex(1, state_[cur_].id);
    bindTex(2, burn_[cur_].id);
    glUniform1i(loc(pEmit_, "deposit"), 0);
    glUniform1i(loc(pEmit_, "prev"), 1);
    glUniform1i(loc(pEmit_, "burned"), 2);
    float share[3], keep[3], col[9];
    for (int i = 0; i < 3; i++) {
        const auto& p = ph.part[i];
        share[i] = p.share;
        keep[i] = std::exp(-dt / p.tau);
        Rgb k = xyY(p.x, p.y, p.Y);
        col[i * 3] = k.r; col[i * 3 + 1] = k.g; col[i * 3 + 2] = k.b;
    }
    glUniform3fv(loc(pEmit_, "share"), 1, share);
    glUniform3fv(loc(pEmit_, "keep"), 1, keep);
    glUniform3fv(loc(pEmit_, "col"), 3, col);
    Rgb low = ph.lowX > 0 ? xyY(ph.lowX, ph.lowY, ph.part[0].Y) : Rgb{0, 0, 0};
    glUniform3f(loc(pEmit_, "colLow"), low.r, low.g, low.b);
    glUniform1f(loc(pEmit_, "shift"), ph.lowX > 0 ? 1.f : 0.f);
    glUniform1f(loc(pEmit_, "dt"), dt);
    glUniform1f(loc(pEmit_, "persist"), s.persistence);
    glUniform1i(loc(pEmit_, "store"), s.store);
    // positive ions slowly lift the unwritten mesh: long persistence fades to green
    glUniform1f(loc(pEmit_, "fade"), .004f * std::min(s.persistence / 10, 1.f));
    glUniform1f(loc(pEmit_, "burnRate"), s.burn ? .0006f * ph.burn : 0.f);
    glBindVertexArray(empty_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    cur_ = nxt;

    // --- eye ------------------------------------------------------------------
    // Vision fuses flashes above roughly 40 Hz (AN115 table 3-3). Do that sum here,
    // in linear light: at high refresh rates one frame holds only a sliver of the
    // figure, far brighter than a monitor can show, and would clip.
    glUseProgram(pCopy_);
    glUniform1i(loc(pCopy_, "t"), 0);
    glUniform1f(loc(pCopy_, "w"), 1);
    bindTex(0, light_.id);
    attach({eye_.id});
    glEnable(GL_BLEND);
    glBlendColor(0, 0, 0, 1 - std::exp(-dt / .022f));
    glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBlendFunc(GL_ONE, GL_ONE);
    glDisable(GL_BLEND);

    // --- scope camera ---------------------------------------------------------
    if (exposing_) {
        attach({expo_.id});
        if (exposed_ == 0) glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(pCopy_);
        bindTex(0, light_.id);
        glUniform1i(loc(pCopy_, "t"), 0);
        glUniform1f(loc(pCopy_, "w"), std::min(dt, shutter_ - exposed_) / shutter_);
        glEnable(GL_BLEND);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_BLEND);
        exposed_ += dt;
        if (exposed_ >= shutter_ * .999f) exposing_ = false;
    }
}

void Crt::bloom(unsigned src) {  // light scattered inside the faceplate
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glBindVertexArray(empty_);
    glUseProgram(pDown_);
    glUniform1i(loc(pDown_, "t"), 0);
    for (auto& m : mip_) {
        attach({m.id});
        glViewport(0, 0, m.w, m.h);
        bindTex(0, src);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        src = m.id;
    }
    glUseProgram(pUp_);
    glUniform1i(loc(pUp_, "t"), 0);
    glUniform1f(loc(pUp_, "w"), .85f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (size_t i = mip_.size() - 1; i > 0; i--) {
        attach({mip_[i - 1].id});
        glViewport(0, 0, mip_[i - 1].w, mip_[i - 1].h);
        bindTex(0, mip_[i].id);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_BLEND);
}

void Crt::draw(int fbo, int x, int y, int w, int h, const CrtSettings& s, bool exposed) {
    unsigned src = exposed ? expo_.id : eye_.id;
    const bool glows = caption && inkGlows;
    if (glows) {  // add the letters to the beam's light
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glBindVertexArray(empty_);
        attach({mixed_.id});
        glViewport(0, 0, w_, h_);
        glUseProgram(pCopy_);
        bindTex(0, src);
        glUniform1i(loc(pCopy_, "t"), 0);
        glUniform1f(loc(pCopy_, "w"), 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glUseProgram(pInk_);
        bindTex(0, caption);
        glUniform1i(loc(pInk_, "caption"), 0);
        glUniform2f(loc(pInk_, "ratio"), 1, 1);  // to the faceplate, see kGlassFs
        glUniform1f(loc(pInk_, "lod"), std::max(0.f, std::log2(1280.f / float(h_))));
        glUniform3f(loc(pInk_, "ink"), ink[0] / s.bright, ink[1] / s.bright, ink[2] / s.bright);  // has its own knob
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_BLEND);
        src = mixed_.id;
    }
    bloom(src);
    glBindFramebuffer(GL_FRAMEBUFFER, unsigned(fbo));
    glViewport(x, y, w, h);
    glUseProgram(pGlass_);
    bindTex(0, src);
    bindTex(1, mip_[0].id);
    glUniform1i(loc(pGlass_, "light"), 0);
    glUniform1i(loc(pGlass_, "glow"), 1);
    glUniform1f(loc(pGlass_, "halo"), s.halo);
    glUniform1f(loc(pGlass_, "bright"), s.bright);
    glUniform1f(loc(pGlass_, "curve"), curvature(s.bend));
    glUniform1f(loc(pGlass_, "fit"), glassFit(curvature(s.bend)));
    glUniform1f(loc(pGlass_, "scale"), s.scale);
    glUniform1f(loc(pGlass_, "room"), s.room);
    glUniform1i(loc(pGlass_, "caption"), 2);
    glUniform1f(loc(pGlass_, "print"), caption ? 1.f : 0.f);
    glUniform3f(loc(pGlass_, "ink"), glows ? 0 : ink[0], glows ? 0 : ink[1], glows ? 0 : ink[2]);
    glUniform1f(loc(pGlass_, "cursor"), cursor ? 1.f : 0.f);
    if (caption) bindTex(2, caption);
    glUniform3fv(loc(pGlass_, "filt"), 1, kFilterColors[s.filter]);
    glUniform1f(loc(pGlass_, "polar"), s.filter == 4 ? .1f : 1.f);  // reflections cancelled
    glUniform2f(loc(pGlass_, "half_"), halfW * 1.07f, halfH * 1.07f);
    glUniform2f(loc(pGlass_, "grid"), halfW, halfH);
    glUniform2f(loc(pGlass_, "size"), float(w), float(h));
    glBindVertexArray(empty_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glActiveTexture(GL_TEXTURE0);
}
