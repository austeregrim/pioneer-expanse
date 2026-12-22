// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _RENDERER_H
#define _RENDERER_H

#include "Graphics.h"
#include "Light.h"
#include "Span.h"
#include "Stats.h"
#include "Types.h"
#include "core/StringHash.h"
#include "graphics/BufferCommon.h"
#include "matrix4x4.h"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

struct SDL_Window;

namespace Graphics {

	/*
	 * Renderer base class. A Renderer draws points, lines, triangles.
	 * It is also used to create render states, materials and vertex/index buffers.
	 */

	class IndexBuffer;
	class Material;
	class MaterialDescriptor;
	class MeshObject;
	class RenderState;
	class RenderTarget;
	class Texture;
	class TextureDescriptor;
	class UniformBuffer;
	class VertexArray;
	class VertexBuffer;

	struct VertexFormatDesc;
	struct VertexBindingDesc;
	struct RenderStateDesc;
	struct RenderTargetDesc;

	// Dynamic ship forward/landing spotlight payload (48-byte std140 UBO element)
	struct SpotLight {
		vector3f position = vector3f(0.0f);               // View-space position (meters)
		float range = 0.0f;                               // Max effective range (meters); <= 0 inactive
		vector3f direction = vector3f(0.0f, 0.0f, -1.0f); // Normalized view-space light direction
		float innerCos = 0.96f;                           // cos(innerHalfAngle)
		vector3f color = vector3f(0.0f);                  // Linear RGB * intensity
		float outerCos = 0.86f;                           // cos(outerHalfAngle)
	};

	static constexpr uint32_t MAX_SPOT_LIGHTS = 4;

	enum class PerfPass : uint8_t {
		SKYBOX_BG = 0,
		TERRAIN,
		ATMOSPHERE,
		CLOUDS,
		SURFACE_SCATTER,
		RINGS_BELTS,
		MODELS_SHIPS,
		WEATHER_FX,
		POST_OVERLAYS,
		PIGUI,
		RESOLVE_BLIT,
		COUNT
	};

	inline const char *GetPerfPassName(PerfPass pass)
	{
		switch (pass) {
		case PerfPass::SKYBOX_BG: return "Skybox & Stars";
		case PerfPass::TERRAIN: return "Terrain (GeoSphere/GasGiant)";
		case PerfPass::ATMOSPHERE: return "Atmosphere (Rayleigh/Mie)";
		case PerfPass::CLOUDS: return "Clouds (Dual-Deck)";
		case PerfPass::SURFACE_SCATTER: return "Surface Scatter (Rocks/Ice)";
		case PerfPass::RINGS_BELTS: return "Rings & Asteroid Belts";
		case PerfPass::MODELS_SHIPS: return "Ships, Stations & Models";
		case PerfPass::WEATHER_FX: return "Weather FX (Rain/Lightning)";
		case PerfPass::POST_OVERLAYS: return "Lens Flare & Overlays";
		case PerfPass::PIGUI: return "PiGui / HUD";
		case PerfPass::RESOLVE_BLIT: return "MSAA Resolve / Blit";
		default: return "Unknown";
		}
	}

	inline const char *GetPerfPassSettingHint(PerfPass pass)
	{
		switch (pass) {
		case PerfPass::SKYBOX_BG: return "Skybox Filler Stars, Procedural Milky Way";
		case PerfPass::TERRAIN: return "Planet Detail, Water/Ice Quality, Scattering, MSAA";
		case PerfPass::ATMOSPHERE: return "Atmosphere Quality, Realistic Scattering, MSAA";
		case PerfPass::CLOUDS: return "Atmosphere Quality";
		case PerfPass::SURFACE_SCATTER: return "Scatter Quality / Amount";
		case PerfPass::RINGS_BELTS: return "Volumetric Rings";
		case PerfPass::MODELS_SHIPS: return "City Detail, Enhanced Graphics";
		case PerfPass::WEATHER_FX: return "Weather FX Quality";
		case PerfPass::POST_OVERLAYS: return "Enhanced Graphics (Lens Flare)";
		case PerfPass::PIGUI: return "UI / Debug Overlays";
		case PerfPass::RESOLVE_BLIT: return "MSAA (AntiAliasingMode)";
		default: return "";
		}
	}

	struct GpuPassStats {
		float gpuMs = 0.0f;
		float cpuMs = 0.0f;
		uint32_t drawCalls = 0;
		uint32_t tris = 0;
	};

	struct GpuPerfSnapshot {
		bool supported = false;
		bool active = false;
		bool spanOverflow = false;
		float totalGpuMs = 0.0f;
		float swapWaitMs = 0.0f;
		int msaaSamples = 0;
		std::string glRenderer;
		std::string glVersion;
		std::array<GpuPassStats, size_t(PerfPass::COUNT)> passes{};
	};

	// Renderer base, functions return false if
	// failed/unsupported
	class Renderer {
	private:
		typedef std::pair<std::string, std::string> TextureCacheKey;
		typedef std::map<TextureCacheKey, RefCountedPtr<Texture> *> TextureCacheMap;

	public:
		using TextureCache = TextureCacheMap;

		Renderer(SDL_Window *win, int width, int height);
		virtual ~Renderer();

		virtual const char *GetName() const = 0;
		virtual RendererType GetRendererType() const = 0;

		virtual void WriteRendererInfo(std::ostream &out) const {}

		virtual void CheckRenderErrors(const char *func = nullptr, const int line = -1) const {}

		virtual bool SupportsInstancing() = 0;
		virtual bool SupportsCompressedTextures() const { return true; }

		SDL_Window *GetSDLWindow() const { return m_window; }
		virtual void OnWindowResized() {};

		float GetDisplayAspect() const { return static_cast<float>(m_width) / static_cast<float>(m_height); }
		int GetWindowWidth() const { return m_width; }
		int GetWindowHeight() const { return m_height; }
		virtual int GetMaximumNumberAASamples() const = 0;

		virtual void SetVSyncEnabled(bool enabled) = 0;

		//get supported minimum for z near and maximum for z far values
		virtual bool GetNearFarRange(float &near_, float &far_) const = 0;

		virtual bool BeginFrame() = 0;
		virtual bool EndFrame() = 0;
		//traditionally gui happens between endframe and swapbuffers
		virtual bool SwapBuffers() = 0;

		// returns currently bound render target (if any)
		virtual RenderTarget *GetRenderTarget() = 0;
		//set 0 to render to screen
		virtual bool SetRenderTarget(RenderTarget *) = 0;

		// Copy a portion of one render target to another, optionally scaling the target
		virtual void CopyRenderTarget(RenderTarget *src, RenderTarget *dst, ViewportExtents srcRect, ViewportExtents dstRect, bool linearFilter = true) = 0;

		// Perform an MSAA resolve from a multisampled render target to regular render target
		// No scaling can be performed.
		virtual void ResolveRenderTarget(RenderTarget *src, RenderTarget *dst, ViewportExtents rect) = 0;

		// Set the scissor extents. This has no effect if not drawing with a renderstate using scissorTest.
		// In particular, the scissor state will not affect clearing the screen.
		virtual bool SetScissor(ViewportExtents scissor) = 0;

		//clear color and depth buffer
		virtual bool ClearScreen(const Color &c = Color::BLACK, bool depthBuffer = true) = 0;

		//clear depth buffer
		virtual bool ClearDepthBuffer() = 0;

		virtual bool SetViewport(ViewportExtents vp) = 0;
		virtual ViewportExtents GetViewport() const = 0;

		//set the model view matrix
		virtual bool SetTransform(const matrix4x4f &m) = 0;
		virtual matrix4x4f GetTransform() const = 0;

		//set projection matrix
		virtual bool SetPerspectiveProjection(float fov, float aspect, float near_, float far_) = 0;
		virtual bool SetOrthographicProjection(float xmin, float xmax, float ymin, float ymax, float zmin, float zmax) = 0;
		virtual bool SetProjection(const matrix4x4f &m) = 0;
		virtual matrix4x4f GetProjection() const = 0;

		virtual bool SetWireFrameMode(bool enabled) = 0;

		virtual bool SetLightIntensity(Uint32 numlights, const float *intensity) = 0;
		virtual bool SetLights(Uint32 numlights, const Light *l) = 0;
		const Light &GetLight(const Uint32 idx) const
		{
			assert(idx < 4);
			return m_lights[idx];
		}
		virtual Uint32 GetNumLights() const { return 0; }
		virtual void SetSpotLights(uint32_t numLights, const SpotLight *lights) {}
		virtual bool SetAmbientColor(const Color &c) = 0;
		const Color &GetAmbientColor() const { return m_ambient; }

		//drawing functions
		// TODO: placeholder API; here until CommandLists are exposed
		// and all code can safely deal with async drawing
		virtual bool FlushCommandBuffers() = 0;

		// All drawing commands are assumed to defer execution of the command
		// until the next commandlist flush. This is to batch GPU data updates
		// and ensure state changes are minimal and internally consistent.
		// If the calling code really needs all pending draw commands to be
		// executed before making state changes, call FlushCommandBuffers to
		// manually synchronize.

		// Upload and draw the contents of this VertexArray. Should be used for highly dynamic geometry that changes per-frame.
		// The contents of the VertexArray will be cached internally by the renderer and uploaded in bulk.
		virtual bool DrawBuffer(const VertexArray *v, Material *m) = 0;
		// Draw a single mesh object (vertex+index buffer) using the given material.
		virtual bool DrawMesh(MeshObject *, Material *) = 0;
		// Draw the given vertex buffer(s) + index buffer with the given material, optionally instanced.
		// The number of elements drawn must be manually specified. At least one vertex buffer must be present,
		// but the index buffer is not required.
		// The specified offsets in the buffer bindings are elements, not bytes.
		virtual void Draw(Span<const BufferBinding<VertexBuffer>> vtxBuffers, BufferBinding<IndexBuffer> idx, Material *m, uint32_t numElements, uint32_t numInstances = 1) = 0;

		//creates a unique material based on the descriptor. It will not be deleted automatically.
		virtual Material *CreateMaterial(const std::string &shader, const MaterialDescriptor &desc, const RenderStateDesc &stateDesc, const VertexFormatDesc &vertexFormat) = 0;
		// Make a copy of the given material with a possibly new descriptor or render state.
		virtual Material *CloneMaterial(const Material *mat, const MaterialDescriptor &desc, const RenderStateDesc &stateDesc, const VertexFormatDesc &vertexFormat) = 0;
		virtual Texture *CreateTexture(const TextureDescriptor &descriptor) = 0;
		virtual RenderTarget *CreateRenderTarget(const RenderTargetDesc &) = 0; //returns nullptr if unsupported
		// Create a buffer containing enough space for numVertices with a byte size per vertex equal to stride
		virtual VertexBuffer *CreateVertexBuffer(BufferUsage, uint32_t numVertices, uint32_t stride) = 0;
		virtual IndexBuffer *CreateIndexBuffer(Uint32 size, BufferUsage, IndexBufferSize = INDEX_BUFFER_32BIT) = 0;
		virtual UniformBuffer *CreateUniformBuffer(Uint32 size, BufferUsage) = 0;

		// Create a new mesh object that wraps the given vertex and index buffers.
		virtual MeshObject *CreateMeshObject(const VertexFormatDesc &desc, VertexBuffer *vertexBuffer, IndexBuffer *indexBuffer = nullptr) = 0;

		// Create a new mesh object and vertex buffer, and upload data from the given vertex array. Optionally associate the given index buffer.
		// This is a convenience function to avoid boilerplate needed to set up a vertex buffer and mesh object from a vertex array.
		// This function is not suitable for transient geometry; prefer DrawBuffer instead.
		virtual MeshObject *CreateMeshObjectFromArray(const VertexArray *vertexArray, IndexBuffer *indexBuffer = nullptr, BufferUsage usage = BUFFER_USAGE_STATIC) = 0;

		// Allocate and return a frame-temporary vertex buffer binding for the given vertex data.
		// Intended to be used for per-frame instance data and VertexArray buffers.
		// The vertex data is not guaranteed to be synced to the GPU until FlushCommandBuffers() has been called.
		// The BufferUsage parameter is implied to be BUFFER_USAGE_DYNAMIC.
		virtual BufferBinding<VertexBuffer> CreateTempVertexBuffer(uint32_t numElements, uint32_t stride) = 0;

		// Return a reference to the render state desc that is used by the given material.
		virtual const RenderStateDesc &GetMaterialRenderState(const Material *mat) = 0;

		Texture *GetCachedTexture(const std::string &type, const std::string &name);
		void AddCachedTexture(const std::string &type, const std::string &name, Texture *texture);
		void RemoveCachedTexture(const std::string &type, const std::string &name);
		void RemoveAllCachedTextures();

		const TextureCache &GetTextureCache() { return m_textureCache; }

		virtual bool ReloadShaders() = 0;

		// take a ticket representing the current renderer state. when the ticket
		// is deleted, the renderer state is restored
		// XXX state must die
		class StateTicket {
		public:
			StateTicket(Renderer *r) :
				m_renderer(r)
			{
				m_renderer->PushState();
				m_storedVP = m_renderer->GetViewport();
				m_storedProj = m_renderer->GetProjection();
				m_storedMV = m_renderer->GetTransform();
				m_storedRT = m_renderer->GetRenderTarget();
			}

			virtual ~StateTicket()
			{
				m_renderer->PopState();
				m_renderer->SetRenderTarget(m_storedRT);
				m_renderer->SetViewport(m_storedVP);
				m_renderer->SetTransform(m_storedMV);
				m_renderer->SetProjection(m_storedProj);
			}

			StateTicket(const StateTicket &) = delete;
			StateTicket &operator=(const StateTicket &) = delete;

		private:
			Renderer *m_renderer;
			RenderTarget *m_storedRT;
			matrix4x4f m_storedProj;
			matrix4x4f m_storedMV;
			ViewportExtents m_storedVP;
		};

		// Temporarily save the current transform matrix to do non-destructive drawing.
		class MatrixTicket {
		public:
			MatrixTicket(Renderer *r) :
				MatrixTicket(r, r->GetTransform())
			{
			}

			MatrixTicket(Renderer *r, const matrix4x4f &newMat) :
				m_renderer(r)
			{
				m_storedMat = m_renderer->GetTransform();
				m_renderer->SetTransform(newMat);
			}

			virtual ~MatrixTicket()
			{
				m_renderer->SetTransform(m_storedMat);
			}

			MatrixTicket(const MatrixTicket &) = delete;
			MatrixTicket &operator=(const MatrixTicket &) = delete;

		private:
			Renderer *m_renderer;
			matrix4x4f m_storedMat;
		};

		virtual bool Screendump(ScreendumpState &sd) { return false; }
		virtual bool ScreendumpRenderTarget(RenderTarget *rt, ScreendumpState &sd) { return false; }
		virtual int GetMaxTextureSize() const { return 4096; }

		void SetEnhancedGraphics(bool enabled) { m_enhancedGraphics = enabled; }
		bool IsEnhancedGraphicsEnabled() const { return m_enhancedGraphics; }

		void SetHdrAutoExposure(bool enabled) { m_hdrAutoExposure = enabled; }
		bool IsHdrAutoExposureEnabled() const { return m_hdrAutoExposure; }
		void SetSceneExposure(float exposure) { m_sceneExposure = exposure; }
		float GetSceneExposure() const { return m_sceneExposure; }
		void SetStarWhiteBalance(bool enabled) { m_starWhiteBalance = enabled; }
		bool IsStarWhiteBalanceEnabled() const { return m_starWhiteBalance; }
		void SetSpectralScanMode(int mode) { m_spectralScanMode = mode; }
		int GetSpectralScanMode() const { return m_spectralScanMode; }
		void SetPlanetLightFlash(const Color4f &flash) { m_planetLightFlash = flash; }
		const Color4f &GetPlanetLightFlash() const { return m_planetLightFlash; }

		void SetShaderTime(float seconds) { m_shaderTime = seconds; }
		float GetShaderTime() const { return m_shaderTime; }

		virtual void SetPerfProfilingEnabled(bool) {}
		virtual bool IsPerfProfilingEnabled() const { return false; }
		virtual void BeginPerfPass(PerfPass) {}
		virtual void EndPerfPass(PerfPass) {}
		virtual const GpuPerfSnapshot &GetGpuPerfSnapshot() const
		{
			static const GpuPerfSnapshot s_empty{};
			return s_empty;
		}

		Stats &GetStats() { return m_stats; }

		// Returns a hashed name for referring to material constant slots and other constant-size string names
		static constexpr size_t GetName(std::string_view s) { return hash_64_fnv1a(s.data(), s.size()); }

	protected:
		int m_width;
		int m_height;
		Color m_ambient;
		Light m_lights[4];
		Stats m_stats;
		SDL_Window *m_window;
		bool m_enhancedGraphics = true;
		bool m_hdrAutoExposure = true;
		float m_sceneExposure = 1.0f;
		bool m_starWhiteBalance = true;
		int m_spectralScanMode = 0; // 0=Optical, 1=Spectral, 2=Enhanced
		float m_shaderTime = 0.0f;
		Color4f m_planetLightFlash = Color4f(0.0f, 0.0f, 0.0f, 0.0f);

		virtual void PushState() = 0;
		virtual void PopState() = 0;

	private:
		TextureCacheMap m_textureCache;
	};

	class ScopedPerfPass {
	public:
		ScopedPerfPass(Renderer *r, PerfPass pass) :
			m_renderer(r), m_pass(pass)
		{
			if (m_renderer)
				m_renderer->BeginPerfPass(m_pass);
		}
		~ScopedPerfPass()
		{
			if (m_renderer)
				m_renderer->EndPerfPass(m_pass);
		}
		ScopedPerfPass(const ScopedPerfPass &) = delete;
		ScopedPerfPass &operator=(const ScopedPerfPass &) = delete;

	private:
		Renderer *m_renderer;
		PerfPass m_pass;
	};

} // namespace Graphics

#endif
