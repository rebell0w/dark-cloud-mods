#ifdef DC_RAYTRACE
// Is anything of the towns' or floors' own models in the way? (People and leaves are not in the traced scene.)
uniform accelerationStructureEXT dc_tlas;
bool blocked(vec3 from, vec3 dir, float far_) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, dc_tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, 0xFF, from, 0.0, dir, far_);
    while (rayQueryProceedEXT(q)) {}
    return rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}
#endif
