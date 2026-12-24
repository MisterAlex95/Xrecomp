#version 450
/* A clear of some colour channels only (the pipeline's write mask): vkCmdClearAttachments writes them all. */
layout(push_constant) uniform Push { vec4 color; } pc;
layout(location = 0) out vec4 o;
void main()
{
    o = pc.color;
}
