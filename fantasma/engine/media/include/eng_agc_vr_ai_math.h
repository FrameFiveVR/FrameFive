#pragma once
/* CPU boundary for the checked-in shader's uniform convention.
 * Renderer view tangents: left, right, up, down.
 * Compiled AI shader: left, right, down, up (subtracts uTan.z for y).
 * This changes no shader instructions; the supplied gfx1013 ISA stays valid. */
static inline void eng_agc_ai_shader_frustum(const float view[4], float shader[4])
{
    shader[0] = view[0];
    shader[1] = view[1];
    shader[2] = view[3];
    shader[3] = view[2];
}
