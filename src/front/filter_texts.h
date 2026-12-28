// Picture filters that come with the program: the same eleven as Toronja Loader's, by the same file names, and "sharper" (front/filters.h).
#pragma once
struct FilterText { const char *file, *text; };
inline constexpr FilterText k_filter_texts[] = {
    {"antenna-cable.glsl", R"GLSL(// name: Old TV cable
// about: A television by its antenna cable: the colours run into each other, and fine detail turns into colours that aren't there.
const float RAINBOW = 0.55, LINES = 0.18;
vec3 to_yiq(vec3 c) { return vec3(dot(c, vec3(0.299, 0.587, 0.114)), dot(c, vec3(0.596, -0.274, -0.322)), dot(c, vec3(0.211, -0.523, 0.312))); }
vec3 to_rgb(vec3 c) { return vec3(c.x + 0.956 * c.y + 0.621 * c.z, c.x - 0.272 * c.y - 0.647 * c.z, c.x - 1.106 * c.y + 1.703 * c.z); }
vec3 filter_at(vec2 p) {
    float y = floor(p.y) + 0.5, turn = 2.0944;       // (a third of the colour wave each pixel, and it moves with the line and the picture)
    float phase = mod(floor(p.y) + mod(FRAME, 2.0), 3.0) * turn;
    vec3 sum = vec3(0.0);
    float light = 0.0, all = 0.0, all_light = 0.0;
    for (int i = -5; i <= 5; i++) {
        float x = float(i) * 0.7;
        vec3 c = to_yiq(soft(vec2(p.x + x, y)));
        float w = exp(-x * x * 0.16), n = exp(-x * x * 1.6);
        float wave = (p.x + x) * turn + phase;
        light += c.x * n, all_light += n;
        sum.yz += (c.yz + (c.x * 2.0 * RAINBOW) * vec2(cos(wave), sin(wave))) * w, all += w;
    }
    vec3 c = vec3(light / all_light, sum.yz / all);
    vec3 rgb = to_rgb(c);
    float d = abs(fract(p.y) - 0.5) * 2.0;
    rgb *= 1.0 + LINES * 0.4 - LINES * d * d;
    return clamp(rgb, 0.0, 1.0);
}
)GLSL"},
    {"crt.glsl", R"GLSL(// name: CRT television
// about: A curved tube: its lines, thicker where it is brighter, its coloured stripes and a little glow.
const float CURVE = 0.035, STRIPES = 0.22, GLOW = 0.12;
vec3 row(vec2 p, float y) {  // a line of the picture at this column, a little soft across
    return (soft(vec2(p.x - 0.35, y)) + 2.0 * soft(vec2(p.x, y)) + soft(vec2(p.x + 0.35, y))) * 0.25;
}
vec3 filter_at(vec2 p) {
    vec2 at = p / PICTURE * 2.0 - 1.0;
    at *= 1.0 + CURVE * at.yx * at.yx;
    vec2 edge = smoothstep(vec2(1.0), vec2(0.985), abs(at));
    if (edge.x * edge.y <= 0.0) return vec3(0.0);
    p = (at * 0.5 + 0.5) * PICTURE;
    float y = floor(p.y) + 0.5, d = p.y - y;
    vec3 sum = vec3(0.0);
    for (int i = -1; i <= 1; i++) {
        vec3 c = row(p, y + float(i));
        c *= c;
        vec3 wide = mix(vec3(0.24), vec3(0.42), sqrt(c));  // (the beam)
        vec3 z = (d - float(i)) / wide;
        sum += c * exp(-z * z * 0.9) * 1.25;
    }
    vec3 around = soft(p + vec2(1.6, 0.6)) + soft(p + vec2(-1.6, -0.6)) + soft(p + vec2(0.6, -1.6)) + soft(p + vec2(-0.6, 1.6));
    sum += around * around * (GLOW / 16.0 * 4.0);
    float stripe = mod(floor(gl_FragCoord.x), 3.0);
    vec3 mask = vec3(stripe == 0.0, stripe == 1.0, stripe == 2.0);
    sum *= 1.0 - STRIPES + mask * STRIPES * 2.2;
    sum *= 1.0 - 0.18 * dot(at * at, at * at);
    return sqrt(clamp(sum, 0.0, 1.0)) * edge.x * edge.y;
}
)GLSL"},
    {"dot-matrix.glsl", R"GLSL(// name: Dot matrix
// about: The first Game Boy's screen: each pixel a square dot apart from the next, with its shadow on the panel behind.
const float DOT = 0.86, SHADOW = 0.28;
const vec2 FALLS = vec2(0.22, 0.26);
float inside(vec2 p, float blur) {  // is this point of the pixel in its dot?
    vec2 d = abs(fract(p) - 0.5) * 2.0;
    vec2 e = 1.0 - smoothstep(vec2(DOT - blur), vec2(DOT + blur), d);
    return e.x * e.y;
}
vec3 filter_at(vec2 p) {
    float blur = clamp(1.0 / SCALE.x, 0.02, 0.4);
    vec3 panel = max(pixel(p), max(pixel(p + vec2(1.0, 0.0)), pixel(p + vec2(0.0, 1.0))));
    panel = mix(panel, vec3(bright(panel)), 0.25) * 0.94 + 0.05;
    vec2 s = p - FALLS;
    float shade = (1.0 - bright(pixel(s))) * inside(s, blur * 3.0) * SHADOW;
    vec3 behind = panel * (1.0 - shade), c = pixel(p);
    float solid = inside(p, blur) * mix(0.72, 1.0, 1.0 - bright(c));
    return mix(behind, c, solid);
}
)GLSL"},
    {"glow.glsl", R"GLSL(// name: Glow
// about: Bright things shine over what is around them, as lights at night.
const float SHINE = 0.55, FROM = 0.70;
vec3 lit(vec2 p) {
    vec3 c = soft(p);
    return c * c * smoothstep(FROM, 1.0, max(c.r, max(c.g, c.b)));
}
vec3 filter_at(vec2 p) {
    vec3 sum = lit(p) * 1.5;
    for (int i = 0; i < 8; i++) {
        float a = float(i) * 0.7854 + 0.3;
        vec2 d = vec2(cos(a), sin(a));
        sum += lit(p + d * 1.6) + lit(p + d.yx * 3.4) * 0.6 + lit(p + d * 6.0) * 0.3;
    }
    sum *= SHINE / 16.7 * 1.6;
    vec3 c = sharp(p);
    return 1.0 - (1.0 - c) * (1.0 - clamp(sum, 0.0, 1.0));
}
)GLSL"},
    {"in-the-shade.glsl", R"GLSL(// name: In the shade
// about: A portable's screen with no light of its own, in the soft light of a room: its pixels leave their shadow on the panel, and nothing shines on it.
// The same screen as "In the sun", with light that comes from everywhere above and from nowhere in particular: the shadow is short and
// soft, white is the panel's own grey, and there is no reflection.
const vec2 FALLS = vec2(0.60, 0.80);                 // how far the shadow falls, in pixels
const float SHADOW = 0.62, SLOW = 0.18;              // how dark it is; what remains of the last picture
const vec3 PANEL = vec3(0.88, 0.89, 0.81);
vec3 under(vec2 p) { return (soft(p + vec2(0.4, 0.15)) + soft(p + vec2(-0.15, 0.4)) + soft(p + vec2(-0.4, -0.15)) + soft(p + vec2(0.15, -0.4))) * 0.25; }
vec3 filter_at(vec2 p) {
    vec2 at = p / PICTURE;
    vec3 c = mix(pixel(p), before(p), SLOW);
    c = mix(vec3(bright(c)), c, 0.88);               // (with little light behind them, colours are paler and black is a dark grey)
    c = 0.13 + 0.87 * c;
    vec2 d = abs(fract(p) - 0.5) * 2.0, blur = clamp(1.8 / SCALE, 0.05, 0.6);
    vec2 in_it = 1.0 - smoothstep(1.0 - blur, vec2(1.0), d);
    c = mix(vec3(1.0), c, 0.62 + 0.38 * in_it.x * in_it.y);  // between one pixel and the next the panel is seen
    vec3 shade = 0.12 + 0.44 * (under(p - FALLS) + under(p - FALLS * 2.1));
    c *= PANEL * mix(vec3(1.0), shade, SHADOW);
    vec2 rim = smoothstep(vec2(0.0), vec2(5.0, 9.0) / PICTURE, at);  // the frame around it stands higher: its shadow falls from the top and the left
    return c * (1.03 - 0.10 * at.y) * (0.72 + 0.28 * rim.x * rim.y);
}
)GLSL"},
    {"in-the-sun.glsl", R"GLSL(// name: In the sun
// about: A portable's screen with no light of its own. The sun goes through its pixels, and they leave their shadow on the panel behind.
// The light crosses the pixels twice: coming in, at a slant (so what it brings is the shadow of the ones beside), and going out to the eye.
const vec2 FALLS = vec2(0.95, 1.25);                 // how far the shadow falls, in pixels: the sun is above, to the left
const float SHADOW = 0.60, OWN = 0.85, SLOW = 0.22;  // how dark it is, and the pixel itself; what remains of the last picture
const vec3 PANEL = vec3(0.93, 0.95, 0.84);
float grain(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
vec3 through(vec2 p) {  // what a pixel lets pass: never nothing; and all of it between one and the next
    vec3 c = mix(pixel(p), before(p), SLOW);
    vec2 d = abs(fract(p) - 0.5) * 2.0, blur = clamp(1.4 / SCALE, 0.04, 0.5);
    vec2 in_it = 1.0 - smoothstep(1.0 - blur * 1.6, vec2(1.0), d);
    c = 0.10 + 0.90 * c;
    return mix(vec3(1.0), c, mix(0.55, 1.0, in_it.x * in_it.y));
}
vec3 filter_at(vec2 p) {
    vec2 at = p / PICTURE;
    vec2 s = p - FALLS;
    vec3 light = through(s) * 2.0 + through(s + vec2(0.38, 0.12)) + through(s + vec2(-0.38, -0.12)) + through(s + vec2(0.12, -0.38)) + through(s + vec2(-0.12, 0.38));
    light /= 6.0;                                    // (soft: the panel is some way behind)
    vec3 c = PANEL * pow(light, vec3(SHADOW)) * pow(through(p), vec3(OWN));
    float shine = exp(-pow((at.x * 0.8 + at.y - 0.55) * 2.2, 2.0));  // the sky on the panel, in a slanting band
    c *= 0.93 + 0.13 * shine;
    c *= 0.985 + 0.03 * grain(floor(gl_FragCoord.xy * 0.5));
    c += vec3(0.05, 0.05, 0.045) * shine;            // and on the glass
    vec2 rim = smoothstep(vec2(0.0), 5.0 / PICTURE, at);  // the frame around it has a shadow too
    c *= 0.80 + 0.20 * min(rim.x, 1.0) * min(rim.y, 1.0);
    return clamp(c, 0.0, 1.0);
}
)GLSL"},
    {"lcd.glsl", R"GLSL(// name: Portable's LCD
// about: The screen of a portable console from near: red, green and blue in each pixel, and the gaps between them.
const float COLOUR = 0.32, GAP = 0.30;
vec3 filter_at(vec2 p) {
    vec3 c = sharp(p);
    c *= c;
    vec2 q = fract(p);
    float third = q.x * 3.0;
    vec3 off = abs(third - vec3(0.5, 1.5, 2.5));
    off = min(off, 3.0 - off);
    vec3 mask = 1.0 - COLOUR + COLOUR * 2.1 * (1.0 - smoothstep(0.35, 0.95, off));
    vec2 soft_edge = clamp(1.5 / SCALE, 0.05, 0.5), d = min(q, 1.0 - q);
    vec2 gap = 1.0 - GAP * vec2(0.55, 1.0) * (1.0 - smoothstep(vec2(0.0), soft_edge, d));
    c *= mask * gap.x * gap.y * 1.12;
    return sqrt(clamp(c, 0.0, 1.0));
}
)GLSL"},
    {"painting.glsl", R"GLSL(// name: Painting
// about: Flat strokes of the colours around each point, as with a brush.
const float BRUSH = 1.2;
// how even a corner of the surroundings is (w: the less, the more even), and its colour
vec4 corner(vec3 a, vec3 b, vec3 c, vec3 d) {
    vec3 mean = (a + b + c + d) * 0.25;
    return vec4(mean, (dot(a, a) + dot(b, b) + dot(c, c) + dot(d, d)) * 0.25 - dot(mean, mean));
}
vec3 filter_at(vec2 p) {
    // (nine points for the four corners, which share them: each read is of four of the picture's already)
    vec3 q[9];
    for (int k = 0; k < 9; k++) q[k] = soft(p + vec2(float(k % 3 - 1), float(k / 3 - 1)) * BRUSH);
    vec4 a = corner(q[4], q[5], q[7], q[8]), b = corner(q[4], q[3], q[7], q[6]), c = corner(q[4], q[5], q[1], q[2]), d = corner(q[4], q[3], q[1], q[0]);
    // (the even ones count for nearly everything)
    vec4 even = vec4(a.w, b.w, c.w, d.w), w = 1.0 / (even * even * 40000.0 + 0.02);
    vec3 paint = (a.rgb * w.x + b.rgb * w.y + c.rgb * w.z + d.rgb * w.w) / dot(w, vec4(1.0));
    float cloth = sin(p.x * 6.2832) * sin(p.y * 6.2832);
    return clamp(paint * (1.0 + 0.025 * cloth), 0.0, 1.0);
}
)GLSL"},
    {"scanlines.glsl", R"GLSL(// name: Scanlines
// about: A flat screen with a dark line between each two of the picture's.
const float DARK = 0.45;
vec3 filter_at(vec2 p) {
    vec3 c = sharp(p);
    float d = abs(fract(p.y) - 0.5) * 2.0;
    float line = SCALE.y < 2.5 ? step(0.5, fract(p.y)) : smoothstep(0.35, 1.0, d);
    c *= 1.0 - DARK * line * (1.0 - 0.45 * bright(c));
    return min(c * 1.12, 1.0);
}
)GLSL"},
    {"sharper.glsl", R"GLSL(// name: Sharper
// about: For a picture drawn smaller than the screen. It's enlarged along its edges, which stay thin and clean and not blurred.
vec3 filter_at(vec2 at) {
    ivec2 n = textureSize(map, 0);
    vec2 p = at / PICTURE * vec2(n) - 0.5, f = fract(p);
    ivec2 b = ivec2(floor(p));
    // The four pixels around, as they were drawn. All that's worked out from the others stays between them: where they're alike, that's all
    vec3 c[16];
    for (int k = 0; k < 4; k++) c[5 + (k & 1) + 4 * (k >> 1)] = texelFetch(map, clamp(b + ivec2(k & 1, k >> 1), ivec2(0), n - 1), 0).rgb;
    vec3 low = min(min(c[5], c[6]), min(c[9], c[10])), high = max(max(c[5], c[6]), max(c[9], c[10])), apart = high - low;
    if (max(apart.r, max(apart.g, apart.b)) < 0.025) return mix(mix(c[5], c[6], f.x), mix(c[9], c[10], f.x), f.y);
    // Eight more around those: the square's corners are too far to count
    float l[16];
    for (int k = 0; k < 12; k++) {
        int i = k < 2 ? k + 1 : k < 10 ? k + 2 : k + 3;
        ivec2 o = ivec2(i & 3, i >> 2) - 1;
        if (o != (o & 1)) c[i] = texelFetch(map, clamp(b + o, ivec2(0), n - 1), 0).rgb;
        l[i] = bright(c[i]);
    }
    // Which way the brightness changes, a line's two sides counting as one: by twice its angle
    vec3 t = vec3(0.0);
    for (int k = 0; k < 4; k++) {
        ivec2 o = ivec2(k & 1, k >> 1);
        int m = 5 + o.x + 4 * o.y;
        vec2 g = vec2(l[m + 1] - l[m - 1], l[m + 4] - l[m - 4]), w = mix(1.0 - f, f, vec2(o));
        t += vec3(g.x * g.x - g.y * g.y, 2.0 * g.x * g.y, dot(g, g)) * (w.x * w.y);
    }
    float turned = length(t.xy), edge = turned / (t.z + 0.001) * smoothstep(0.0, 0.03, t.z);
    vec2 d = turned > 0.0 ? t.xy / turned : vec2(1.0, 0.0), across = d.x > -0.999 ? normalize(vec2(1.0 + d.x, d.y)) : vec2(0.0, 1.0);
    // Their mean, by how near each is: nearer along the edge than across it
    vec2 wide = vec2(0.15 + 0.075 * edge, 0.15 - 0.0975 * edge);
    vec3 sum = vec3(0.0);
    float all = 0.0;
    for (int k = 0; k < 12; k++) {
        int i = k < 2 ? k + 1 : k < 10 ? k + 2 : k + 3;
        vec2 v = vec2(float(i & 3), float(i >> 2)) - 1.0 - f, a = vec2(dot(v, across), dot(v, vec2(-across.y, across.x)));
        float r = max(0.0, 1.0 - dot(a * a, wide)), w = r * r;
        w *= w, w *= 1.3 * w * w - 0.3;
        sum += c[i] * w, all += w;
    }
    return clamp(sum / all, low, high);
}
)GLSL"},
    {"smooth-edges.glsl", R"GLSL(// name: Smooth edges
// about: Draws the steps of slanted lines as straight edges, as if the picture had more pixels.
// 3d: as it is
float apart(vec3 a, vec3 b) {  // how different two colours look
    vec3 d = a - b;
    float y = bright(d);
    return abs(y) * 48.0 + abs(d.b - y) * 7.0 + abs(d.r - y) * 6.0;
}
// one corner of the pixel e; x and y point to it. The colours around: f and h beside it, i between them, b and d across, g and k at the two other corners
// q: where in the pixel, from its centre, towards the corner
vec3 corner(vec3 now, vec3 e, vec2 c, vec2 x, vec2 y, vec3 f, vec3 h, vec3 i, vec3 b, vec3 d, vec3 g, vec3 k, float ef, float eh, vec2 q, float blur) {
    if (ef + eh < 1.0) return now;
    vec3 f4 = pixel(c + 2.0 * x), h5 = pixel(c + 2.0 * y), i4 = pixel(c + 2.0 * x + y), i5 = pixel(c + x + 2.0 * y);
    float ek = apart(e, k), eg = apart(e, g);
    float along = ek + eg + apart(i, h5) + apart(i, f4) + 4.0 * apart(h, f);
    float across = apart(h, d) + apart(h, i5) + apart(f, i4) + apart(f, b) + 4.0 * apart(e, i);
    if (along >= across) return now;
    vec3 other = ef <= eh ? f : h;
    float fg = apart(f, g), hk = apart(h, k);
    float edge = q.x + q.y - 0.5;                                      // the line that joins the middles of the two sides
    if (fg * 2.0 <= hk && eg > 1.0) edge = max(edge, (q.x + 2.0 * q.y - 0.5) * 0.7);  // a flatter one
    if (hk * 2.0 <= fg && ek > 1.0) edge = max(edge, (2.0 * q.x + q.y - 0.5) * 0.7);  // a steeper one
    return mix(now, other, smoothstep(-blur, blur, edge));
}
vec3 filter_at(vec2 p) {
    vec2 c = floor(p) + 0.5, q = p - c, x = vec2(1.0, 0.0), y = vec2(0.0, 1.0);
    float blur = 0.7 / min(SCALE.x, SCALE.y);
    vec3 e = pixel(c), l = pixel(c - x), r = pixel(c + x), u = pixel(c - y), d = pixel(c + y);
    float el = apart(e, l), er = apart(e, r), eu = apart(e, u), ed = apart(e, d);
    if (max(el, er) + max(eu, ed) < 1.0) return e;                     // (most of a picture: no corner has an edge)
    vec3 lu = pixel(c - x - y), ru = pixel(c + x - y), ld = pixel(c - x + y), rd = pixel(c + x + y), now = e;
    now = corner(now, e, c, x, y, r, d, rd, u, l, ld, ru, er, ed, q, blur);
    now = corner(now, e, c, -x, y, l, d, ld, u, r, rd, lu, el, ed, vec2(-q.x, q.y), blur);
    now = corner(now, e, c, x, -y, r, u, ru, d, l, lu, rd, er, eu, vec2(q.x, -q.y), blur);
    now = corner(now, e, c, -x, -y, l, u, lu, d, r, ru, ld, el, eu, -q, blur);
    return now;
}
)GLSL"},
    {"toy-bricks.glsl", R"GLSL(// name: Toy bricks
// about: The picture built with small bricks, each with its stud. Best with a large picture.
vec3 filter_at(vec2 p) {
    vec3 c = pixel(p);
    vec2 q = fract(p) - 0.5;
    float px = 1.0 / min(SCALE.x, SCALE.y), r = length(q), light = 1.0;
    vec2 d = 0.5 - abs(q);
    float edge = 1.0 - smoothstep(0.0, max(0.09, px), min(d.x, d.y));
    light -= edge * (q.x + q.y > 0.0 ? 0.30 : 0.02);                               // the side away from the light
    light -= 0.22 * smoothstep(0.42, 0.28, length(q - vec2(0.07, 0.09))) * smoothstep(0.30 - px, 0.30 + px, r);  // the stud's shadow
    float stud = 1.0 - smoothstep(0.30 - px, 0.30 + px, r);
    float rim = stud * smoothstep(0.20, 0.30, r);
    light += stud * 0.05 - rim * dot(q / max(r, 0.001), vec2(0.62, 0.78)) * 0.28;  // round at the top
    c = c * light + max(light - 1.0, 0.0) * 0.35;
    return clamp(c, 0.0, 1.0);
}
)GLSL"},
};
