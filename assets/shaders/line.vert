#version 460

layout(location = 0) in vec3 a_position;

layout(push_constant) uniform PushConstants
{
   mat4 viewProj;
   vec4 color;
}
pushConstants;

void
main(void)
{
   gl_Position = pushConstants.viewProj * vec4(a_position, 1.0f);
}
