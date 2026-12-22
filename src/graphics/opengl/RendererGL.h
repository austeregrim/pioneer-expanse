// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#pragma once

#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/Types.h"
#include "graphics/VertexBuffer.h"
#include "graphics/UniformBuffer.h"
#include "OpenGLLibs.h"
#include <array>
#include <vector>

typedef void *SDL_GLContext;

namespace Graphics {

	class Texture;
	struct Settings;

	namespace OGL {
		class CommandList;
		class IndexBuffer;
		class Material;
		class MeshObject;
		class RenderState;
		class RenderStateCache;
		class RenderTarget;
		class Shader;
		class UniformBuffer;
		class UniformLinearBuffer;
		class VertexBuffer;
	} // namespace OGL

	class RendererOGL final : public Renderer {
	public:
		static void RegisterRenderer();

		RendererOGL(SDL_Window *window, const Graphics::Settings &vs, SDL_GLContext &glContext);
		~RendererOGL() final;

		const char *GetName() const final;
		RendererType GetRendererType() const final { return RENDERER_OPENGL_3x; }

		void WriteRendererInfo(std::ostream &out) const final;

		void CheckRenderErrors(const char *func = nullptr, const int line = -1) const final { CheckErrors(func, line); }
		static void CheckErrors(const char *func = nullptr, const int line = -1);

		bool SupportsInstancing() final { return true; }

		int GetMaximumNumberAASamples() const final;
		bool GetNearFarRange(float &near_, float &far_) const final;

		void SetVSyncEnabled(bool) override;

		void OnWindowResized() override;

		bool BeginFrame() final;
		bool EndFrame() final;
		bool SwapBuffers() final;

		RenderTarget *GetRenderTarget() final;
		bool SetRenderTarget(RenderTarget *) final;
		bool SetScissor(ViewportExtents) final;

		void CopyRenderTarget(RenderTarget *, RenderTarget *, ViewportExtents, ViewportExtents, bool) final;
		void ResolveRenderTarget(RenderTarget *, RenderTarget *, ViewportExtents) final;

		bool ClearScreen(const Color &c, bool) final;
		bool ClearDepthBuffer() final;

		bool SetViewport(ViewportExtents v) final;
		ViewportExtents GetViewport() const final { return m_viewport; }

		bool SetTransform(const matrix4x4f &m) final;
		matrix4x4f GetTransform() const final { return m_modelViewMat; }

		bool SetPerspectiveProjection(float fov, float aspect, float near_, float far_) final;
		bool SetOrthographicProjection(float xmin, float xmax, float ymin, float ymax, float zmin, float zmax) final;
		bool SetProjection(const matrix4x4f &m) final;
		matrix4x4f GetProjection() const final { return m_projectionMat; }

		bool SetWireFrameMode(bool enabled) final;

		bool SetLightIntensity(Uint32 numlights, const float *intensity) final;
		bool SetLights(Uint32 numlights, const Light *l) final;
		Uint32 GetNumLights() const final { return m_numLights; }
		void SetSpotLights(uint32_t numLights, const SpotLight *lights) final;
		bool SetAmbientColor(const Color &c) final;

		bool FlushCommandBuffers() final;

		bool DrawBuffer(const VertexArray *v, Material *m) final;
		bool DrawMesh(MeshObject *, Material *) final;

		void Draw(Span<const BufferBinding<VertexBuffer>>, BufferBinding<IndexBuffer>, Material *m, uint32_t, uint32_t) final;

		Material *CreateMaterial(const std::string &, const MaterialDescriptor &, const RenderStateDesc &, const VertexFormatDesc &) final;
		Material *CloneMaterial(const Material *, const MaterialDescriptor &, const RenderStateDesc &, const VertexFormatDesc &) final;
		Texture *CreateTexture(const TextureDescriptor &descriptor) final;
		RenderTarget *CreateRenderTarget(const RenderTargetDesc &) final;
		VertexBuffer *CreateVertexBuffer(BufferUsage, uint32_t, uint32_t) final;
		IndexBuffer *CreateIndexBuffer(Uint32 size, BufferUsage, IndexBufferSize) final;
		UniformBuffer *CreateUniformBuffer(Uint32 size, BufferUsage) final;
		MeshObject *CreateMeshObject(const VertexFormatDesc &desc, VertexBuffer *v, IndexBuffer *i) final;
		MeshObject *CreateMeshObjectFromArray(const VertexArray *v, IndexBuffer *i = nullptr, BufferUsage u = BUFFER_USAGE_STATIC) final;

		BufferBinding<VertexBuffer> CreateTempVertexBuffer(uint32_t, uint32_t) final;

		const RenderStateDesc &GetMaterialRenderState(const Graphics::Material *m) final;

		const BufferBinding<UniformBuffer> &GetLightUniformBuffer();
		const BufferBinding<UniformBuffer> &GetSpotLightUniformBuffer();
		OGL::UniformLinearBuffer *GetDrawUniformBuffer(Uint32 size);
		OGL::RenderStateCache *GetStateCache() { return m_renderStateCache.get(); }

		bool ReloadShaders() final;

		bool Screendump(ScreendumpState &sd) final;
		bool ScreendumpRenderTarget(RenderTarget *rt, ScreendumpState &sd) final;
		int GetMaxTextureSize() const final;
		bool SupportsCompressedTextures() const final { return m_useCompressedTextures; }

		void RecordDrawStats(PrimitiveType pt, uint32_t numElements, uint32_t numInstances, PerfPass pass = PerfPass::COUNT);

		void SetPerfProfilingEnabled(bool enabled) final;
		bool IsPerfProfilingEnabled() const final { return m_perfProfilingEnabled; }
		PerfPass GetCurrentPerfPass() const { return (m_perfProfilingEnabled && !m_passStack.empty()) ? m_passStack.back() : PerfPass::COUNT; }
		void BeginPerfPass(PerfPass pass) final;
		void EndPerfPass(PerfPass pass) final;
		const GpuPerfSnapshot &GetGpuPerfSnapshot() const final { return m_gpuPerfSnapshot; }

	protected:
		void PushState() final{};
		void PopState() final{};

		size_t m_frameNum;

		Uint32 m_numLights;
		Uint32 m_numDirLights;
		float m_minZNear;
		float m_maxZFar;
		bool m_useCompressedTextures;
		bool m_useAnisotropicFiltering;
		Uint8 m_anisoSamples;

		// TODO: iterate shaderdef files on startup and cache by Shader name directive rather than filename fragment
		std::vector<std::pair<std::string, OGL::Shader *>> m_shaders;
		std::vector<std::unique_ptr<OGL::UniformLinearBuffer>> m_drawUniformBuffers;
		std::unique_ptr<OGL::RenderStateCache> m_renderStateCache;
		BufferBinding<UniformBuffer> m_lightUniformBuffer;
		BufferBinding<UniformBuffer> m_spotLightUniformBuffer;
		bool m_useNVDepthRanged;
		OGL::RenderTarget *m_activeRenderTarget = nullptr;
		std::unique_ptr<OGL::CommandList> m_drawCommandList;

		matrix4x4f m_modelViewMat;
		matrix4x4f m_projectionMat;
		ViewportExtents m_viewport;

	private:
		static bool initted;

		template <typename T>
		struct TempBuffer {
			std::unique_ptr<T> buffer;
			uint32_t flushed = 0;
		};

		template<typename T>
		using TempBufferPool = std::vector<TempBuffer<T>>;

		TempBufferPool<VertexBuffer> m_tempVtxBuffers;

		static constexpr size_t NUM_QUERY_FRAMES = 4;
		static constexpr size_t MAX_QUERY_SPANS = 128;
		struct QuerySpan {
			GLuint beginQuery = 0;
			GLuint endQuery = 0;
			PerfPass pass = PerfPass::SKYBOX_BG;
		};
		struct QueryFrame {
			std::array<QuerySpan, MAX_QUERY_SPANS> spans{};
			size_t spanCount = 0;
			GLuint lastEndQuery = 0;
			bool pending = false;
		};

		void EnsurePerfQueriesAllocated();
		void StartPerfSpan(PerfPass pass);
		void StopPerfSpan(PerfPass pass);
		void HarvestCompletedGpuQueries();
		void FinalizePerfFrame();

		std::array<QueryFrame, NUM_QUERY_FRAMES> m_queryFrames{};
		bool m_gpuTimersSupported = false;
		bool m_gpuQueriesAllocated = false;
		bool m_perfProfilingEnabled = false;
		bool m_curQueryFrameActive = false;
		size_t m_queryWriteIdx = 0;
		std::vector<PerfPass> m_passStack;
		int m_activeGpuSpanIdx = -1;
		uint64_t m_activeCpuStartTicks = 0;
		std::array<uint64_t, size_t(PerfPass::COUNT)> m_curFrameCpuTicks{};
		std::array<uint32_t, size_t(PerfPass::COUNT)> m_curFrameDrawCalls{};
		std::array<uint32_t, size_t(PerfPass::COUNT)> m_curFrameTris{};
		GpuPerfSnapshot m_gpuPerfSnapshot;

		SDL_GLContext m_glContext;
	};
#define CHECKERRORS() RendererOGL::CheckErrors(__FUNCTION__, __LINE__)

} // namespace Graphics
