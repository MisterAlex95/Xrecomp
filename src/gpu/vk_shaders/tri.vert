#version 450
// CPU-transformed vertices (Nv2aVertexFull): nv2a_gl.c's vertex shader (nv2a_gl_vertex_body) for Vulkan's clip space.
// vp = (2 / width, 2 / height, 1 / zmax, 1 when the device has no depth clamp).
layout(push_constant) uniform P { vec4 vp; float psize; };
layout(location = 0) in vec4 a_pos;
layout(location = 1) in vec4 a_d0;
layout(location = 2) in vec4 a_d1;
layout(location = 3) in float a_fog;
layout(location = 4) in vec4 a_t0;
layout(location = 5) in vec4 a_t1;
layout(location = 6) in vec4 a_t2;
layout(location = 7) in vec4 a_t3;
layout(location = 0) out vec4 v_d0;
layout(location = 1) out vec4 v_d1;
layout(location = 2) out float v_fog;
layout(location = 3) out vec4 v_t0;
layout(location = 4) out vec4 v_t1;
layout(location = 5) out vec4 v_t2;
layout(location = 6) out vec4 v_t3;

void main()
{
    float w = a_pos.w;
    gl_Position = vec4((a_pos.x * vp.x - 1.0) * w, (a_pos.y * vp.y - 1.0) * w, a_pos.z * vp.z * w, w);
    if (vp.w > 0.5)
        gl_Position.z = clamp(gl_Position.z, 0.0, w);
    v_d0 = a_d0;
    v_d1 = a_d1;
    v_fog = a_fog;
    v_t0 = a_t0;
    v_t1 = a_t1;
    v_t2 = a_t2;
    v_t3 = a_t3;
    gl_PointSize = psize;
}
