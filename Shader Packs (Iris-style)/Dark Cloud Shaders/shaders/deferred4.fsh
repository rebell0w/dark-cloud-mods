#version 120
// Smooths the traced light along each surface, 3 apart.
varying vec2 texcoord;
#define APART 3
#include "/lib/smooth.glsl"
