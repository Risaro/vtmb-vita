#pragma once

// Counts guest calls (including redundant and rejected calls) on the single
// D3D command producer. The backend never reads or writes these counters.
#define D3D_METHODS(X) \
    X(SetRenderState) X(SetTexture) X(SetSamplerState) \
    X(SetTextureStageState) X(SetStreamSource) X(SetIndices) \
    X(SetVertexDeclaration) X(SetFVF) X(SetVertexShader) \
    X(SetPixelShader) X(SetVertexShaderConstantF) X(SetVertexShaderConstantI) \
    X(SetVertexShaderConstantB) X(SetPixelShaderConstantF) X(SetPixelShaderConstantI) \
    X(SetPixelShaderConstantB) X(SetRenderTarget) X(SetDepthStencilSurface) \
    X(SetViewport) X(SetScissorRect) X(SetTransform) \
    X(DrawPrimitive) X(DrawIndexedPrimitive) X(DrawPrimitiveUP) \
    X(DrawIndexedPrimitiveUP) X(Clear) X(StretchRect) \
    X(UpdateSurface) X(UpdateTexture) X(GetRenderTargetData) \
    X(CreateVertexBuffer) X(CreateIndexBuffer) X(CreateTexture) \
    X(CreateRenderTarget) X(VertexBuffer_Lock) X(VertexBuffer_Unlock) \
    X(IndexBuffer_Lock) X(IndexBuffer_Unlock) X(Texture_Lock) \
    X(Texture_Unlock) X(CubeTexture_Lock) X(CubeTexture_Unlock) \
    X(Surface_Lock) X(Surface_Unlock) X(VolumeTexture_Lock) \
    X(VolumeTexture_Unlock)

struct d3d_stats {
#define D3D_FIELD(name) unsigned name;
    D3D_METHODS(D3D_FIELD)
#undef D3D_FIELD
};

extern struct d3d_stats *d3d_calls;
#define D3D_COUNT(name) do { if (__builtin_expect(d3d_calls != 0, 0)) d3d_calls->name++; } while (0)
