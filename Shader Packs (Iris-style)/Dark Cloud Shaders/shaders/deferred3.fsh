#version 120
// Smooths the traced light along each surface, 1 apart.
varying vec2 texcoord;
#define APART 1
#include "/lib/smooth.glsl"
