// What pica.hlsl and pica.metal read for a draw, as gpu/pica.h's PicaConstants lays it out.
struct PicaLight
{
    float4 position;    // w: 1 for a directional light
    float4 spot;        // the direction, as the register holds it (already negated); w: not used
    float4 attenuation; // bias, scale
    uint4 colours;      // specular 0, specular 1, diffuse, ambient: 10-bit fields, blue lowest
    uint4 config;       // x: LIGHTi_CONFIG, y: the light's index in the tables
};

struct PicaConstants
{
    float4 position; // scale and offset of the depth (z' = z * x + w * y), scale of the screen's long side, 0
    uint4 mode;      // x: stages | PicaMode bits, y: the alpha test, z: the buffer's updates, w: lights
    uint4 constants[2]; // the stages' constant colours, then the combiner buffer's first one
    uint4 stages[6];    // sources, operands, functions, scales
    uint4 fog;          // x: colour
    uint4 lighting;     // CONFIG0, CONFIG1, the global ambient, 0
    uint4 lutInput;     // absolute, select, scale, 0
    float4 textureScale[3]; // texture coordinates to the bound image's: xy scale, zw offset
    uint4 textures;         // the units' slots: texture | sampler << 16
    PicaLight lights[8];
};
