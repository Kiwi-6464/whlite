// whlite's glass: a rounded slab over the live picture of what lies behind the window. glass.ps1 turns this into glass_shader.h.
cbuffer C : register(b0) {
    float4 box;                       // the slab in pixels of the target: left, top, right, bottom
    float4 tint;                      // a colour of its own, and how much of it
    float2 target, pic;               // sizes in pixels
    float rad, edge, bend, blur;      // corner; width of the rounded edge; how far that bends the light; softness in the middle (pixels)
    float fade, ink, shade, px;       // opacity; 0 = white text on it, 1 = dark text; shadow; one device independent pixel
    float gleam, plain, hold, have;   // brightness of the rim; strength of the tint without a picture; how far the picture is calmed for the text; the picture is there (fades in)
    float flat, spread; float2 quarter; // 0 = the frame, 1 = the middle, 2 = everything; how far the shadow reaches; pixels to a place in the softened copy, 0 = there is none
    float2 org, unused;               // where in the target the picture begins
};
Texture2D back : register(t0), softened : register(t1);
SamplerState lin : register(s0);

// The slab goes in five pieces: the frame with the round edge (0 .. 3), and the flat middle, where much less has to be done.
float4 vs(uint i : SV_VertexID, uint n : SV_InstanceID) : SV_Position {
    float m = spread * 1.2 + 2 * px, s = min(edge + max(0, min(rad, min(box.z - box.x, box.w - box.y) * .5) - edge) * .293 + 1, min(box.z - box.x, box.w - box.y) * .5);
    float4 o = float4(box.xy - m, box.zw + m), q = float4(box.xy + s, box.zw - s), f = flat > 1.5 ? float4(0, 0, target) : flat > .5 ? q : n == 0 ? float4(o.xyz, q.y) : n == 1 ? float4(o.x, q.w, o.zw) : n == 2 ? float4(o.x, q.y, q.xw) : float4(q.zy, o.z, q.w);
    return float4(((i & 1) ? f.z : f.x) / target.x * 2 - 1, 1 - ((i & 2) ? f.w : f.y) / target.y * 2, 0, 1);
}

float slab(float2 p, float2 h, float r) { float2 q = abs(p) - h + r; return min(max(q.x, q.y), 0) + length(max(q, 0)) - r; }   // distance to the edge, negative inside

float4 look(float2 at, float r) {     // the picture at a point, softened over about r pixels
    if (r < .6) return back.SampleLevel(lin, at / pic, 0);
    float z = max(1, r * .78), lod = log2(z); float2 q = at / z - .5, f = frac(q), g = 1 - f, b = (floor(q) + .5) * z;   // a smooth curve over 4 x 4 points of the smaller picture, in four reads
    float2 w0 = g * g * g / 6, w1 = 2. / 3 - f * f * (2 - f) / 2, w3 = f * f * f / 6, w2 = 1 - w0 - w1 - w3, s0 = w0 + w1, s1 = w2 + w3, a = (b + (w1 / s0 - 1) * z) / pic, c = (b + (w3 / s1 + 1) * z) / pic;
    return (back.SampleLevel(lin, a, lod) * s0.x + back.SampleLevel(lin, float2(c.x, a.y), lod) * s1.x) * s0.y + (back.SampleLevel(lin, float2(a.x, c.y), lod) * s0.x + back.SampleLevel(lin, c, lod) * s1.x) * s1.y;
}

float4 body(float4 c) {   // livelier, and calmer where text would drown in it; without a picture (yet) simply see-through
    float l = dot(c.rgb, float3(.30, .59, .11)), x = saturate((l - lerp(.30, .75, ink)) / lerp(.70, -.75, ink)), there = c.a * have;
    float3 night = lerp(l + (c.rgb - l) * 1.12, 0, hold * x * x * (3 - 2 * x)), day = 1 - (1 - l) * (1 - hold) * lerp(.8, 1, smoothstep(.4, 1, 1 - l)) + (c.rgb - l) * .9;   // on a light page a dark spot shows as soft grey, strongest in its heart, so it never looks bigger than it is
    float3 g = lerp(lerp(night, day, ink), tint.rgb, tint.a * (1 - .75 * ink));
    return float4(lerp(tint.rgb * plain, g, there), lerp(plain, 1, there));
}
float4 lit(float4 g, float li) { return float4(g.rgb * (1 - li) + li, g.a + (1 - g.a) * li); }

// A strong softness is worked out once for every new picture, colours and all, on a quarter of the size: the flat middle is then only one read.
float4 calm(float2 at) {   // four overlapping reads: as smooth as one very wide one, which would show the squares of the smallest picture
    float o = blur * .42, r = blur * .56;
    return lit(body((look(at + float2(-o, -o), r) + look(at + float2(o, -o), r) + look(at + float2(-o, o), r) + look(at + float2(o, o), r)) * .25), .05 * gleam);
}
float4 quart(float4 pos : SV_Position) : SV_Target { return calm(pos.xy * 4); }
float4 wide(float2 at) { [branch] if (quarter.x > 0) return softened.SampleLevel(lin, at * quarter, 0); return calm(at); }
float4 middle(float4 pos : SV_Position) : SV_Target { return wide(pos.xy - org) * fade; }

float4 ps(float4 pos : SV_Position) : SV_Target {
    float2 h = (box.zw - box.xy) * .5, p = pos.xy - (box.xy + box.zw) * .5; float r = min(rad, min(h.x, h.y)), d = slab(p, h, r), in_ = saturate(.5 - d);
    [branch] if (in_ <= 0) { float sd = max(slab(p - float2(0, spread * .19), h, r), 0) / spread, sh = saturate(1 - sd); return float4(0, 0, 0, shade * sh * sh * sh * fade); }

    [branch] if (d <= -edge) return wide(pos.xy - org) * fade;
    float2 q = abs(p) - h + r, n = sign(p) * (min(q.x, q.y) > 0 ? q / length(q) : q.x > q.y ? float2(1, 0) : float2(0, 1));   // straight away from the edge
    float t = saturate(1 + d / edge), k = 1 - sqrt(saturate(1 - t * t));   // 0 where the slab is flat .. 1 at its edge; how much a round edge bends there
    float2 off = -n * bend * k, at = pos.xy - org; float4 c = wide(at + off);

    // light: a thin, calm line on the rim, a little brighter towards two opposite corners
    float up = dot(n, float2(-.50, -.866)), rim = smoothstep(-1.9 * px, -.8 * px, d) * gleam * (.62 + .38 * up * up) * (up > 0 ? 1 : .80);
    return (lit(c, saturate(rim + t * t * t * gleam * .06 * max(up, 0))) * in_ + float4(0, 0, 0, shade * (1 - in_))) * fade;
}
