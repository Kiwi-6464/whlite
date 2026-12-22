// The genie mesh: one triangle strip, the window picture mapped onto it. Compiled ahead of time into shaders.h (scripts/compile_genie.py).
struct VI { float2 p : POSITION; float2 uv : TEXCOORD0; float2 e : TEXCOORD1; float2 k : TEXCOORD2; };
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; float2 e : TEXCOORD1; float2 k : TEXCOORD2; };
// e: where the point lies in the window, 0..1 across and down (for the edges); k.x: opacity, k.y: corner radius in pixels

VO vs(VI i) { VO o; o.p = float4(i.p, 0, 1); o.uv = i.uv; o.e = i.e; o.k = i.k; return o; }

Texture2D tex : register(t0);
SamplerState smp : register(s0);

float4 ps(VO i) : SV_Target {
    float3 c = tex.Sample(smp, i.uv).rgb;
    float2 d = min(i.e, 1 - i.e) / max(fwidth(i.e), 1e-6);   // pixels from this pixel's centre to the nearest edge, across and down
    float a = saturate(min(d.x, d.y) + 0.5);                  // smooth slanted edges; a straight edge on the pixel grid stays sharp
    float R = i.k.y;
    if (R > 0) { float2 q = max(R - d, 0); a = min(a, saturate(R - length(q) + 0.5)); }   // rounded corners, as Windows 11 draws them
    a *= i.k.x;
    return float4(c * a, a);
}
