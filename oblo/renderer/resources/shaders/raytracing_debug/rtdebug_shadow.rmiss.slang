struct shadow_payload
{
    bool isShadowed;
};

[shader("miss")]
void main(inout shadow_payload payload)
{
    payload.isShadowed = false;
}
