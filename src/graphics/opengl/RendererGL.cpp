// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "RendererGL.h"
#include "MathUtil.h"
#include "RefCounted.h"
#include <SDL_video.h>
#include "StringF.h"

#include "graphics/Graphics.h"
#include "graphics/Light.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Texture.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"

#include "CommandBufferGL.h"
#include "GLDebug.h"
#include "MaterialGL.h"
#include "Program.h"
#include "RenderStateCache.h"
#include "RenderTargetGL.h"
#include "Shader.h"
#include "TextureGL.h"
#include "UniformBuffer.h"
#include "VertexBufferGL.h"

#include "core/Log.h"
#include "graphics/opengl/OpenGLLibs.h"

#include <SDL.h>

#include <cstddef> //for offsetof
#include <iterator>
#include <ostream>
#include <sstream>

// legacy migration check
#define CHECK_VERTEX_FORMAT_MATCH 0

using RenderPassCmd = Graphics::OGL::CommandList::RenderPassCmd;

// 1MB vertex draw buffer should be enough for most cases, right?
static constexpr uint32_t DYNAMIC_DRAW_BUFFER_SIZE = 1 << 20;

namespace Graphics {

	const char *gl_framebuffer_error_to_string(GLuint st);

	static bool CreateWindowAndContext(const char *name, const Graphics::Settings &vs, SDL_Window *&window, SDL_GLContext &context)
	{
		PROFILE_SCOPED()
		Uint32 winFlags = 0;

		winFlags |= SDL_WINDOW_OPENGL;
#ifdef PIONEER_GLES
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		if (vs.enableDebugMessages) SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#else
		// We'd like a context that implements OpenGL 3.2 to allow creation of multisampled textures
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
		// Request core profile as we're uninterested in old fixed-function API
		// also cannot initialise 3.x context on OSX with anything but CORE profile
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
		// OSX doesn't care about forward-compatible flag, but it's good practice.
		if (vs.gl3ForwardCompatible) SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
		if (vs.enableDebugMessages) SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif

		// Don't request a depth/stencil/multisample buffer.
		// We'll render to an offscreen buffer supporting these features and blit to the OS window from there.
		// This is for multiple reasons:
		// - we need a 32-bit float depth buffer
		// - we'd like to be able to render at e.g. 1600x900 and display on a 3200x1800 screen for laptops
		// - changing graphics settings like antialiasing or resolution doesn't require restarting the game (or recreating the window)
		// - we need to MSAA resolve before running post-processing
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);

		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		// TODO: verify and enable sRGB-correct rendering through the entire pipeline
		// SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, 1);

		// need at least 24-bit color
		// alpha channel will be present on main render target instead of window surface
		SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
		SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
		SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);

		// HACK (sturnclaw): request RGBA backbuffer specifically for the purpose of using
		// it as an intermediate multisample resolve target with RGBA textures.
		// See ResolveRenderTarget() for more details
		SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);

		// Exclusive fullscreen should minimize on focus loss; windowed and borderless should stay visible
		SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, (vs.windowMode == WINDOW_MODE_FULLSCREEN) ? "1" : "0");

		winFlags |= (vs.hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
		if (!vs.hidden) {
			if (vs.windowMode == WINDOW_MODE_FULLSCREEN)
				winFlags |= SDL_WINDOW_FULLSCREEN;
			else if (vs.windowMode == WINDOW_MODE_BORDERLESS)
				winFlags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
		}

		if (vs.canBeResized)
			winFlags |= SDL_WINDOW_RESIZABLE;

		window = SDL_CreateWindow(name, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, vs.width, vs.height, winFlags);
		if (!window)
			return false;

		context = SDL_GL_CreateContext(window);
		if (!context) {
			SDL_DestroyWindow(window);
			window = nullptr;
			return false;
		}

		return true;
	}

	static Renderer *CreateRenderer(const Settings &vs)
	{
		PROFILE_SCOPED()
		assert(vs.rendererType == Graphics::RendererType::RENDERER_OPENGL_3x);

		const std::string name("Pioneer");
		SDL_Window *window = nullptr;
		SDL_GLContext glContext = nullptr;

		bool ok = CreateWindowAndContext(name.c_str(), vs, window, glContext);
		if (!ok) {
			Error("Failed to set video mode: %s", SDL_GetError());
			return nullptr;
		}

		SDLSurfacePtr surface = LoadSurfaceFromFile(vs.iconFile);
		if (surface)
			SDL_SetWindowIcon(window, surface.Get());

		SDL_SetWindowTitle(window, vs.title);
		SDL_ShowCursor(0);

		SDL_GL_SetSwapInterval((vs.vsync != 0) ? -1 : 0);

		Graphics::Settings actualSettings = vs;
		int drawableW = vs.width;
		int drawableH = vs.height;
		SDL_GL_GetDrawableSize(window, &drawableW, &drawableH);
		if (drawableW > 0 && drawableH > 0) {
			actualSettings.width = drawableW;
			actualSettings.height = drawableH;
		}

		return new RendererOGL(window, actualSettings, glContext);
	}

	struct LightData {
		Color4f diffuse;
		Color4f specular;
		vector3f position;
		float w;
	};
	static_assert(sizeof(LightData) == 48, "LightData glsl struct has incorrect size/alignment in C++");

	struct SpotLightUBO {
		Graphics::SpotLight lights[Graphics::MAX_SPOT_LIGHTS];
		float count;
		float pad[3];
	};
	static_assert(sizeof(Graphics::SpotLight) == 48, "SpotLight glsl struct has incorrect size/alignment in C++");
	static_assert(sizeof(SpotLightUBO) == 208, "SpotLightUBO glsl struct has incorrect size/alignment in C++");

	// static method instantiations
	void RendererOGL::RegisterRenderer()
	{
		Graphics::RegisterRenderer(Graphics::RENDERER_OPENGL_3x, CreateRenderer);
	}

	// static member instantiations
	bool RendererOGL::initted = false;

	// typedefs
	typedef std::vector<std::pair<MaterialDescriptor, OGL::Program *>>::const_iterator ProgramIterator;

	// ----------------------------------------------------------------------------
	RendererOGL::RendererOGL(SDL_Window *window, const Graphics::Settings &vs, SDL_GLContext &glContext) :
		Renderer(window, vs.width, vs.height),
		m_frameNum(0),
		m_numLights(0),
		m_numDirLights(0)
		//the range is very large due to a "logarithmic z-buffer" trick used
		//http://outerra.blogspot.com/2009/08/logarithmic-z-buffer.html
		//http://www.gamedev.net/blog/73/entry-2006307-tip-of-the-day-logarithmic-zbuffer-artifacts-fix/
		,
		m_minZNear(0.001f),
		m_maxZFar(100000000.0f),
		m_useCompressedTextures(false),
		m_activeRenderTarget(0),
		m_glContext(glContext)
	{
		PROFILE_SCOPED()
		const char *sdl_driver = SDL_GetCurrentVideoDriver();
		Log::Info("SDL video driver used: {}", sdl_driver ? sdl_driver : "unknown");

#ifdef PIONEER_GLES
		if (vs.enableDebugMessages)
			GLDebug::Enable();

		const char *glVerStr = reinterpret_cast<const char *>(glGetString(GL_VERSION));
		Log::Info("OpenGL ES version: {}", glVerStr ? glVerStr : "unknown");

		const bool hasS3TC = HasGLExtension("GL_EXT_texture_compression_s3tc");
		Log::Info("GL_EXT_texture_compression_s3tc: {}", hasS3TC ? "supported" : "absent (using CPU DXT fallback)");

		m_useNVDepthRanged = false;
		if (HasGLExtension("GL_EXT_clip_control")) {
			using PFNGLCLIPCONTROLEXTPROC = void(GL_APIENTRY *)(GLenum, GLenum);
			auto clipControlEXT = reinterpret_cast<PFNGLCLIPCONTROLEXTPROC>(eglGetProcAddress("glClipControlEXT"));
			if (clipControlEXT) {
				glDepthRangef(0.0f, 1.0f);
				clipControlEXT(GL_LOWER_LEFT_EXT, GL_ZERO_TO_ONE_EXT);
				Log::Info("Reverse-Z enabled via GL_EXT_clip_control");
			} else {
				Log::Warning("GL_EXT_clip_control listed but eglGetProcAddress returned null");
			}
		} else {
			Log::Warning("GL_EXT_clip_control not supported on this GLES device");
		}

		TextureBuilder::Init();
		m_useCompressedTextures = vs.useTextureCompression && hasS3TC;
#else
		glewExperimental = true;

		GLenum glew_err = glewInit();
#ifdef GLEW_ERROR_NO_GLX_DISPLAY
		if (glew_err == GLEW_ERROR_NO_GLX_DISPLAY
		    && (!strcmp(sdl_driver, "wayland") || !strcmp(sdl_driver, "KMSDRM"))) {
			Log::Info("Ignoring GLEW_ERROR_NO_GLX_DISPLAY as the video backend does not support GLX.");
			glew_err = GLEW_OK;
		}
#endif
		if (glew_err != GLEW_OK)
			Error("GLEW initialisation failed: %s", glstr_to_str(glewGetErrorString(glew_err)));

		// pump this once as glewExperimental is necessary but spews a single error
		glGetError();

		if (vs.enableDebugMessages)
			GLDebug::Enable();

		if (!glewIsSupported("GL_VERSION_3_2")) {
			Error(
				"Pioneer can not run on your graphics card as it does not appear to support OpenGL 3.2\n"
				"Please check to see if your GPU driver vendor has an updated driver - or that drivers are installed correctly.");
		}

		if (!glewIsSupported("GL_EXT_texture_compression_s3tc")) {
			if (glewIsSupported("GL_ARB_texture_compression")) {
				GLint intv[4];
				glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &intv[0]);
				if (intv[0] == 0) {
					Error("GL_NUM_COMPRESSED_TEXTURE_FORMATS is zero.\nPioneer can not run on your graphics card as it does not support compressed (DXTn/S3TC) format textures.");
				}
			} else {
				Error(
					"OpenGL extension GL_EXT_texture_compression_s3tc not supported.\n"
					"Pioneer can not run on your graphics card as it does not support compressed (DXTn/S3TC) format textures.");
			}
		}

		if (!glewIsSupported("GL_ARB_vertex_attrib_binding")) {
			Error("OpenGL extension GL_ARB_vertex_attrib_binding not supported.\n"
				  "Pioneer can not run on your graphics card as it does not support vertex attribute bindings.\n"
				  "Please check to see if your GPU driver vendor has an updated driver - or that drivers are installed correctly.");
		}

		// use floating-point reverse-Z depth buffer to remove the need for depth buffer hacks
		m_useNVDepthRanged = false;
		if (glewIsSupported("GL_ARB_clip_control")) {
			glDepthRange(0.0, 1.0);
			glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
		} else if (glewIsSupported("GL_NV_depth_buffer_float")) {
			m_useNVDepthRanged = true;
			glDepthRangedNV(-1, 1);
		} else {
			Error(
				"Pioneer requires the GL_ARB_clip_control or GL_NV_depth_buffer_float OpenGL extensions.\n"
				"These extensions are not supported by your graphics card or graphics driver version.\n"
				"Please check to see if your GPU driver vendor has an updated driver - or that drivers are installed correctly.");
		}

		const char *ver = reinterpret_cast<const char *>(glGetString(GL_VERSION));
		if (vs.gl3ForwardCompatible && strstr(ver, "9.17.10.4229")) {
			Warning("Driver needs GL3ForwardCompatible=0 in config.ini to display billboards (stars, navlights etc.)");
		}

		TextureBuilder::Init();

		const bool useDXTnTextures = vs.useTextureCompression;
		m_useCompressedTextures = useDXTnTextures;
#endif

		const bool useAnisotropicFiltering = vs.useAnisotropicFiltering;
		m_useAnisotropicFiltering = useAnisotropicFiltering;
		m_anisoSamples = vs.anisoSamples > 0 ? Uint8(vs.anisoSamples) : (useAnisotropicFiltering ? 16 : 0);

		//XXX bunch of fixed function states here!
		glCullFace(GL_BACK);
		glFrontFace(GL_CCW);
		glEnable(GL_CULL_FACE);
		glEnable(GL_DEPTH_TEST);
		// use floating-point reverse-Z depth buffer to remove the need for depth buffer hacks
		glDepthFunc(GL_GEQUAL);
		// clear to 0.0 for use with reverse-Z
#ifdef PIONEER_GLES
		glClearDepthf(0.0f);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
#else
		glClearDepth(0.0);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
		glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
		glEnable(GL_PROGRAM_POINT_SIZE);

		glHint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST);
#endif
		glHint(GL_FRAGMENT_SHADER_DERIVATIVE_HINT, GL_NICEST);

		CHECKERRORS();

		// create the state cache immediately after establishing baseline state.
		m_renderStateCache.reset(new OGL::RenderStateCache());

		// check enum PrimitiveType matches OpenGL values
		static_assert(POINTS == GL_POINTS);
		static_assert(LINE_SINGLE == GL_LINES);
		static_assert(LINE_LOOP == GL_LINE_LOOP);
		static_assert(LINE_STRIP == GL_LINE_STRIP);
		static_assert(TRIANGLES == GL_TRIANGLES);
		static_assert(TRIANGLE_STRIP == GL_TRIANGLE_STRIP);
		static_assert(TRIANGLE_FAN == GL_TRIANGLE_FAN);

		m_drawCommandList.reset(new OGL::CommandList(this));

		m_viewport = ViewportExtents(0, 0, m_width, m_height);
		SetRenderTarget(nullptr);

		m_drawUniformBuffers.reserve(8);
		GetDrawUniformBuffer(0);

		m_lightUniformBuffer = {};
		m_spotLightUniformBuffer = {};

		const char *glRen = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
		const char *glVer = reinterpret_cast<const char *>(glGetString(GL_VERSION));
		m_gpuPerfSnapshot.glRenderer = glRen ? glRen : "Unknown";
		m_gpuPerfSnapshot.glVersion = glVer ? glVer : "Unknown";
		m_gpuPerfSnapshot.msaaSamples = vs.requestedSamples;
#ifdef PIONEER_GLES
		m_gpuTimersSupported = false;
#else
		m_gpuTimersSupported = (glewIsSupported("GL_VERSION_3_3") || glewIsSupported("GL_ARB_timer_query")) &&
			(glGenQueries != nullptr) && (glDeleteQueries != nullptr) &&
			(glQueryCounter != nullptr) && (glGetQueryObjectuiv != nullptr) && (glGetQueryObjectui64v != nullptr);
#endif
		m_gpuPerfSnapshot.supported = m_gpuTimersSupported;
	}

	RendererOGL::~RendererOGL()
	{
		if (m_gpuQueriesAllocated && glDeleteQueries) {
			for (QueryFrame &qf : m_queryFrames) {
				for (QuerySpan &sp : qf.spans) {
					if (sp.beginQuery != 0) {
						glDeleteQueries(1, &sp.beginQuery);
						sp.beginQuery = 0;
					}
					if (sp.endQuery != 0) {
						glDeleteQueries(1, &sp.endQuery);
						sp.endQuery = 0;
					}
				}
			}
			m_gpuQueriesAllocated = false;
		}
		for (auto &buffer : m_drawUniformBuffers) {
			buffer.reset();
		}

		m_lightUniformBuffer = {};
		m_spotLightUniformBuffer = {};

		m_tempVtxBuffers.clear();

		// HACK ANDYC - this crashes when shutting down? They'll be released anyway right?
		while (!m_shaders.empty()) {
			delete m_shaders.back().second;
			m_shaders.pop_back();
		}

		SDL_GL_DeleteContext(m_glContext);
	}

	const char *RendererOGL::GetName() const
	{
		// since 15/10/2020 we've been requiring OpenGL 3.2
		return "OpenGL 3.2, with extensions, renderer";
	}

	static const char *gl_error_to_string(GLenum err)
	{
		switch (err) {
		case GL_NO_ERROR: return "(no error)";
		case GL_INVALID_ENUM: return "invalid enum";
		case GL_INVALID_VALUE: return "invalid value";
		case GL_INVALID_OPERATION: return "invalid operation";
		case GL_INVALID_FRAMEBUFFER_OPERATION: return "invalid framebuffer operation";
		case GL_OUT_OF_MEMORY: return "out of memory";
		default: return "(unknown error)";
		}
	}

	const char *gl_framebuffer_error_to_string(GLuint st)
	{
		switch (st) {
		case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:
			return "INCOMPLETE_ATTACHMENT";
		case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT:
			return "INCOMPLETE_MISSING_ATTACHMENT";
#ifndef PIONEER_GLES
		case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER:
			return "INCOMPLETE_DRAW_BUFFER";
		case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER:
			return "INCOMPLETE_READ_BUFFER";
#endif
		case GL_FRAMEBUFFER_UNSUPPORTED:
			return "FRAMEBUFFER_UNSUPPORTED";
		default:
			return "Unknown reason";
		}
	}

	static void dump_and_clear_opengl_errors(std::ostream &out, GLenum first_error = GL_NO_ERROR)
	{
		GLenum err = ((first_error == GL_NO_ERROR) ? glGetError() : first_error);
		if (err != GL_NO_ERROR) {
			out << "errors: ";
			do {
				out << gl_error_to_string(err) << " ";
				err = glGetError();
			} while (err != GL_NO_ERROR);
			out << std::endl;
		}
	}

	static void dump_opengl_value(std::ostream &out, const char *name, GLenum id, int num_elems)
	{
		assert(num_elems > 0 && num_elems <= 4);
		assert(name);

#ifdef PIONEER_GLES
		GLfloat e[4];
		glGetFloatv(id, e);
#else
		GLdouble e[4];
		glGetDoublev(id, e);
#endif

		GLenum err = glGetError();
		if (err == GL_NO_ERROR) {
			out << name << " = " << e[0];
			for (int i = 1; i < num_elems; ++i)
				out << ", " << e[i];
			out << "\n";
		} else {
			while (err != GL_NO_ERROR) {
				if (err == GL_INVALID_ENUM) {
					out << name << " -- not supported\n";
				} else {
					out << name << " -- unexpected error (" << err << ") retrieving value\n";
				}
				err = glGetError();
			}
		}
	}

	void RendererOGL::WriteRendererInfo(std::ostream &out) const
	{
		out << "OpenGL version " << glGetString(GL_VERSION);
		out << ", running on " << glGetString(GL_VENDOR);
		out << " " << glGetString(GL_RENDERER) << "\n";

		// Log this information to output as well to aid error reporting
		Output("OpenGL version %s, running on %s %s",
			(const char *)glGetString(GL_VERSION),
			(const char *)glGetString(GL_VENDOR),
			(const char *)glGetString(GL_RENDERER));

		out << "Available extensions:"
			<< "\n";
#ifdef PIONEER_GLES
		if (true) {
#else
		if (glewIsSupported("GL_VERSION_3_1")) {
#endif
			out << "Shading language version: " << glGetString(GL_SHADING_LANGUAGE_VERSION) << "\n";
			GLint numext = 0;
			glGetIntegerv(GL_NUM_EXTENSIONS, &numext);
			for (int i = 0; i < numext; ++i) {
				out << "  " << glGetStringi(GL_EXTENSIONS, i) << "\n";
			}
		} else {
			out << "  ";
			std::istringstream ext(reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS)));
			std::copy(
				std::istream_iterator<std::string>(ext),
				std::istream_iterator<std::string>(),
				std::ostream_iterator<std::string>(out, "\n  "));
		}

		out << "\nImplementation Limits:\n";

		// first, clear all OpenGL error flags
		dump_and_clear_opengl_errors(out);

#define DUMP_GL_VALUE(name) dump_opengl_value(out, #name, name, 1)
#define DUMP_GL_VALUE2(name) dump_opengl_value(out, #name, name, 2)

		DUMP_GL_VALUE(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS);
		DUMP_GL_VALUE(GL_MAX_CUBE_MAP_TEXTURE_SIZE);
		DUMP_GL_VALUE(GL_MAX_DRAW_BUFFERS);
		DUMP_GL_VALUE(GL_MAX_ELEMENTS_INDICES);
		DUMP_GL_VALUE(GL_MAX_ELEMENTS_VERTICES);
		DUMP_GL_VALUE(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS);
		DUMP_GL_VALUE(GL_MAX_TEXTURE_IMAGE_UNITS);
		DUMP_GL_VALUE(GL_MAX_TEXTURE_LOD_BIAS);
		DUMP_GL_VALUE(GL_MAX_TEXTURE_SIZE);
		DUMP_GL_VALUE(GL_MAX_VERTEX_ATTRIBS);
		DUMP_GL_VALUE(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS);
		DUMP_GL_VALUE(GL_MAX_VERTEX_UNIFORM_COMPONENTS);
		DUMP_GL_VALUE(GL_NUM_COMPRESSED_TEXTURE_FORMATS);
		DUMP_GL_VALUE(GL_SAMPLE_BUFFERS);
		DUMP_GL_VALUE(GL_SAMPLES);
		DUMP_GL_VALUE2(GL_ALIASED_LINE_WIDTH_RANGE);
		DUMP_GL_VALUE2(GL_MAX_VIEWPORT_DIMS);
#ifndef PIONEER_GLES
		DUMP_GL_VALUE2(GL_SMOOTH_LINE_WIDTH_RANGE);
		DUMP_GL_VALUE2(GL_SMOOTH_POINT_SIZE_RANGE);
#endif

#undef DUMP_GL_VALUE
#undef DUMP_GL_VALUE2

		// enumerate compressed texture formats
		{
			dump_and_clear_opengl_errors(out);
			out << "\nCompressed texture formats:\n";

			GLint nformats;
			GLint formats[128]; // XXX 128 should be enough, right?

			glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &nformats);
			GLenum err = glGetError();
			if (err != GL_NO_ERROR) {
				out << "Get NUM_COMPRESSED_TEXTURE_FORMATS failed\n";
				dump_and_clear_opengl_errors(out, err);
			} else {
				assert(nformats >= 0 && nformats < int(COUNTOF(formats)));
				glGetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, formats);
				err = glGetError();
				if (err != GL_NO_ERROR) {
					out << "Get COMPRESSED_TEXTURE_FORMATS failed\n";
					dump_and_clear_opengl_errors(out, err);
				} else {
					for (int i = 0; i < nformats; ++i) {
						out << stringf("  %0{x#}\n", unsigned(formats[i]));
					}
				}
			}
		}
		// one last time
		dump_and_clear_opengl_errors(out);
	}

	int RendererOGL::GetMaximumNumberAASamples() const
	{
		GLint value = 0;
		glGetIntegerv(GL_MAX_SAMPLES, &value);
		return value;
	}

	bool RendererOGL::GetNearFarRange(float &near_, float &far_) const
	{
		near_ = m_minZNear;
		far_ = m_maxZFar;
		return true;
	}

	void RendererOGL::SetVSyncEnabled(bool enabled)
	{
		SDL_GL_SetSwapInterval(enabled ? -1 : 0);
	}

	void RendererOGL::OnWindowResized()
	{
		SDL_GL_GetDrawableSize(m_window, &m_width, &m_height);
	}

	bool RendererOGL::BeginFrame()
	{
		PROFILE_SCOPED()
		// clear the cached program state (program loading may have trashed it)
		m_renderStateCache->SetProgram(nullptr);

		m_frameNum++;

		HarvestCompletedGpuQueries();
		m_passStack.clear();
		m_activeGpuSpanIdx = -1;
		m_activeCpuStartTicks = 0;
		m_curFrameCpuTicks.fill(0);
		m_curFrameDrawCalls.fill(0);
		m_curFrameTris.fill(0);
		m_gpuPerfSnapshot.spanOverflow = false;

		m_queryWriteIdx = m_frameNum % NUM_QUERY_FRAMES;
		m_curQueryFrameActive = m_perfProfilingEnabled && m_gpuTimersSupported && m_gpuQueriesAllocated && !m_queryFrames[m_queryWriteIdx].pending;
		if (m_curQueryFrameActive) {
			m_queryFrames[m_queryWriteIdx].spanCount = 0;
			m_queryFrames[m_queryWriteIdx].lastEndQuery = 0;
		}

		return true;
	}

	bool RendererOGL::EndFrame()
	{
		PROFILE_SCOPED()
		uint32_t used_tex2d = 0;
		uint32_t used_texCube = 0;
		uint32_t used_texArray2d = 0;
		uint32_t num_tex2d = 0;
		uint32_t num_texCube = 0;
		uint32_t num_texArray2d = 0;

		for (const auto &pair : GetTextureCache()) {
			auto *texture = pair.second->Get();

			uint32_t size = texture->GetTextureMemSize();
			switch (texture->GetDescriptor().type) {
			default:
				assert(0);
			case TextureType::TEXTURE_2D:
				used_tex2d += size;
				num_tex2d++;
				break;
			case TextureType::TEXTURE_CUBE_MAP:
				used_texCube += size;
				num_texCube++;
				break;
			case TextureType::TEXTURE_2D_ARRAY:
				used_texArray2d += size;
				num_texArray2d++;
				break;
			}
		}

		auto &stat = GetStats();
		stat.SetStatCount(Stats::STAT_NUM_TEXTURE2D, num_tex2d);
		stat.SetStatCount(Stats::STAT_MEM_TEXTURE2D, used_tex2d);
		stat.SetStatCount(Stats::STAT_NUM_TEXTUREARRAY2D, num_texArray2d);
		stat.SetStatCount(Stats::STAT_MEM_TEXTUREARRAY2D, used_texArray2d);
		stat.SetStatCount(Stats::STAT_NUM_TEXTURECUBE, num_texCube);
		stat.SetStatCount(Stats::STAT_MEM_TEXTURECUBE, used_texCube);

		uint32_t numAllocs = 0;
		for (auto &buffer : m_drawUniformBuffers) {
			numAllocs += buffer->NumAllocs();
			buffer->Reset();
		}

		for (auto &tmp : m_tempVtxBuffers) {
			tmp.buffer->Reset();
			tmp.buffer->SetVertexCount(0);
			tmp.flushed = 0;
		}

		stat.SetStatCount(Stats::STAT_DYNAMIC_DRAW_BUFFER_INUSE, m_tempVtxBuffers.size());
		stat.SetStatCount(Stats::STAT_DRAW_UNIFORM_BUFFER_INUSE, uint32_t(m_drawUniformBuffers.size()));
		stat.SetStatCount(Stats::STAT_DRAW_UNIFORM_BUFFER_ALLOCS, numAllocs);

		uint32_t numShaderPrograms = 0;
		for (auto &pair : m_shaders)
			numShaderPrograms += pair.second->GetNumVariants();

		stat.SetStatCount(Stats::STAT_NUM_RENDER_STATES, m_renderStateCache->m_stateDescCache.size());
		stat.SetStatCount(Stats::STAT_NUM_SHADER_PROGRAMS, numShaderPrograms);

		m_lightUniformBuffer = {};
		m_spotLightUniformBuffer = {};

		return true;
	}

	static std::string glerr_to_string(GLenum err)
	{
		switch (err) {
		case GL_INVALID_ENUM:
			return "GL_INVALID_ENUM";
		case GL_INVALID_VALUE:
			return "GL_INVALID_VALUE";
		case GL_INVALID_OPERATION:
			return "GL_INVALID_OPERATION";
		case GL_OUT_OF_MEMORY:
			return "GL_OUT_OF_MEMORY";
		default:
			return stringf("Unknown error 0x0%0{x}", err);
		}
	}

	void RendererOGL::CheckErrors(const char *func, const int line)
	{
		GLenum err = glGetError();
		if (err) {
			// static-cache current err that sparked this
			static GLenum s_prevErr = GL_NO_ERROR;
			const bool showWarning = (s_prevErr != err);
			s_prevErr = err;
			// now build info string
			std::stringstream ss;
			assert(func != nullptr && line >= 0);
			ss << "OpenGL error(s) during frame:\n";
			ss << "In function " << std::string(func) << "\nOn line " << std::to_string(line) << "\n";
			while (err != GL_NO_ERROR) {
				ss << glerr_to_string(err) << '\n';
				err = glGetError();
				if (err == GL_OUT_OF_MEMORY) {
					ss << "Out-of-memory on graphics card." << std::endl
					   << "Recommend enabling \"Compress Textures\" in game options." << std::endl
					   << "Also try reducing City and Planet detail settings." << std::endl;
				}
#ifdef _WIN32
				else if (err == GL_INVALID_OPERATION) {
					ss << "Invalid operations can occur if you are using overlay software." << std::endl
					   << "Such as FRAPS, RivaTuner, MSI Afterburner etc." << std::endl
					   << "Please try disabling this kind of software and testing again, thankyou." << std::endl;
				}
#endif
			}
			// show warning dialog or just log to output
			if (showWarning)
				Log::Warning("{}", ss.str());
			else
				Log::Info("{}", ss.str());
		}
	}

	bool RendererOGL::SwapBuffers()
	{
		PROFILE_SCOPED()

		// Reset to a "known good" render state (disable scissor etc.)
		m_renderStateCache->ApplyRenderState(RenderStateDesc{});

		// TODO(sturnclaw): handle upscaling to higher-resolution screens
		// we'll need an intermediate target to resolve to; resolve and rescale are mutually exclusive
		ViewportExtents ext = { 0, 0, m_width, m_height };
		bool isMSAA = m_activeRenderTarget->GetDesc().numSamples > 0;

		{
			ScopedPerfPass resolvePass(this, PerfPass::RESOLVE_BLIT);
			m_drawCommandList->AddBlitRenderTargetCmd(m_activeRenderTarget, nullptr, ext, ext, isMSAA);
		}

		FlushCommandBuffers();
		FinalizePerfFrame();
		CheckRenderErrors(__FUNCTION__, __LINE__);

		const uint64_t swapStart = SDL_GetPerformanceCounter();
		SDL_GL_SwapWindow(m_window);
		const uint64_t swapEnd = SDL_GetPerformanceCounter();
		const uint64_t perfFreq = SDL_GetPerformanceFrequency();
		m_gpuPerfSnapshot.swapWaitMs = (perfFreq > 0)
			? float(double(swapEnd - swapStart) * (1000.0 / double(perfFreq)))
			: 0.0f;

		m_activeRenderTarget = nullptr;
		m_renderStateCache->ResetFrame();
		m_stats.NextFrame();
		return true;
	}

	RenderTarget *RendererOGL::GetRenderTarget()
	{
		return m_activeRenderTarget;
	}

	bool RendererOGL::SetRenderTarget(RenderTarget *rt)
	{
		PROFILE_SCOPED()
		FlushCommandBuffers();
		m_renderStateCache->InvalidateTextures();

		m_activeRenderTarget = static_cast<OGL::RenderTarget *>(rt);
		m_drawCommandList->AddRenderPassCmd(m_activeRenderTarget, m_viewport);
		CheckRenderErrors(__FUNCTION__, __LINE__);

		return true;
	}

	void RendererOGL::CopyRenderTarget(RenderTarget *src, RenderTarget *dst, ViewportExtents srcExtents, ViewportExtents dstExtents, bool linearFilter)
	{
		m_drawCommandList->AddBlitRenderTargetCmd(src, dst, srcExtents, dstExtents, false, false, linearFilter);
		m_drawCommandList->AddRenderPassCmd(m_activeRenderTarget, m_viewport);
	}

	void RendererOGL::ResolveRenderTarget(RenderTarget *src, RenderTarget *dst, ViewportExtents extents)
	{
		bool hasDepthTexture = src->GetDepthTexture() && dst->GetDepthTexture();

		// HACK (sturnclaw): work around NVidia undocumented behavior of using a higher-quality filtering
		// kernel when resolving to window backbuffer instead of offscreen FBO.
		// Otherwise there's a distinct visual quality loss when performing MSAA resolve to offscreen FBO.
		// Ideally this should be replaced by using a custom MSAA resolve shader; however builtin resolve
		// usually has better performance (ref: https://therealmjp.github.io/posts/msaa-resolve-filters/)
		// NOTE: this behavior appears to be independent of setting GL_MULTISAMPLE_FILTER_HINT_NV on Linux
		if (!hasDepthTexture && extents.w <= m_width && extents.h <= m_height) {
			ViewportExtents tmpExtents = { 0, 0, extents.w, extents.h };

			m_drawCommandList->AddBlitRenderTargetCmd(src, nullptr, extents, tmpExtents, true);
			m_drawCommandList->AddBlitRenderTargetCmd(nullptr, dst, tmpExtents, extents, true);
		} else {
			m_drawCommandList->AddBlitRenderTargetCmd(src, dst, extents, extents, true, hasDepthTexture);
		}

		m_drawCommandList->AddRenderPassCmd(m_activeRenderTarget, m_viewport);
	}

	bool RendererOGL::SetScissor(ViewportExtents extents)
	{
		m_drawCommandList->AddScissorCmd(extents);
		return true;
	}

	bool RendererOGL::ClearScreen(const Color &clearColor, bool depth)
	{
		m_drawCommandList->AddClearCmd(true, depth, clearColor);
		return true;
	}

	bool RendererOGL::ClearDepthBuffer()
	{
		m_drawCommandList->AddClearCmd(false, true, Color());
		return true;
	}

	bool RendererOGL::SetWireFrameMode(bool enabled)
	{
		FlushCommandBuffers();
#ifndef PIONEER_GLES
		glPolygonMode(GL_FRONT_AND_BACK, enabled ? GL_LINE : GL_FILL);
#endif
		return true;
	}

	bool RendererOGL::SetViewport(ViewportExtents v)
	{
		m_viewport = v;
		m_drawCommandList->AddRenderPassCmd(m_activeRenderTarget, m_viewport);
		return true;
	}

	bool RendererOGL::SetTransform(const matrix4x4f &m)
	{
		m_modelViewMat = m;
		return true;
	}

	bool RendererOGL::SetPerspectiveProjection(float fov, float aspect, float near_, float far_)
	{
		PROFILE_SCOPED()

		Graphics::SetFov(fov);
		SetProjection(matrix4x4f::PerspectiveMatrix(DEG2RAD(fov), aspect, near_, far_));
		return true;
	}

	bool RendererOGL::SetOrthographicProjection(float xmin, float xmax, float ymin, float ymax, float zmin, float zmax)
	{
		PROFILE_SCOPED()
		const matrix4x4f orthoMat = matrix4x4f::OrthoFrustum(xmin, xmax, ymin, ymax, zmin, zmax);
		SetProjection(orthoMat);
		return true;
	}

	bool RendererOGL::SetProjection(const matrix4x4f &m)
	{
		m_projectionMat = m;
		return true;
	}

	bool RendererOGL::SetLightIntensity(Uint32 numlights, const float *intensity)
	{
		numlights = std::min(numlights, m_numLights);
		for (Uint32 i = 0; i < numlights; i++) {
			m_lights[i].SetIntensity(intensity[i]);
		}

		return true;
	}

	bool RendererOGL::SetLights(Uint32 numlights, const Light *lights)
	{
		PROFILE_SCOPED()

		numlights = std::min(numlights, TOTAL_NUM_LIGHTS);
		if (numlights < 1) {
			m_numLights = 0;
			m_numDirLights = 0;
			return false;
		}

		m_numLights = numlights;
		m_numDirLights = 0;

		using LightUBO = LightData[TOTAL_NUM_LIGHTS];

		// ScopedMap will be released at the end of the function
		auto lightData = GetDrawUniformBuffer(sizeof(LightUBO))->Allocate<LightUBO>(m_lightUniformBuffer);
		assert(lightData.isValid());

		for (Uint32 i = 0; i < numlights; i++) {
			const Light &l = lights[i];
			m_lights[i].SetPosition(l.GetPosition());
			m_lights[i].SetDiffuse(l.GetDiffuse());
			m_lights[i].SetSpecular(l.GetSpecular());

			if (l.GetType() == Light::LIGHT_DIRECTIONAL)
				m_numDirLights++;

			assert(m_numDirLights <= TOTAL_NUM_LIGHTS);

			// Update the GPU-side light data buffer
			LightData &gpuLight = (*lightData.data())[i];
			gpuLight.diffuse = l.GetDiffuse().ToColor4f();
			gpuLight.specular = l.GetSpecular().ToColor4f();
			gpuLight.position = l.GetPosition();
			gpuLight.w = l.GetType() == Light::LIGHT_DIRECTIONAL ? 0.0f : 1.0f;
		}

		return true;
	}

	void RendererOGL::SetSpotLights(uint32_t numLights, const SpotLight *lights)
	{
		const uint32_t clampedCount = lights ? std::min(numLights, Graphics::MAX_SPOT_LIGHTS) : 0u;
		auto spotData = GetDrawUniformBuffer(sizeof(SpotLightUBO))->Allocate<SpotLightUBO>(m_spotLightUniformBuffer);
		assert(spotData.isValid());
		SpotLightUBO &ubo = *spotData.data();
		ubo = {};
		ubo.count = float(clampedCount);
		for (uint32_t i = 0; i < clampedCount; ++i) {
			ubo.lights[i] = lights[i];
		}
	}

	bool RendererOGL::SetAmbientColor(const Color &c)
	{
		m_ambient = c;
		return true;
	}

	bool RendererOGL::DrawBuffer(const VertexArray *v, Material *m)
	{
		PROFILE_SCOPED()

		if (v->IsEmpty()) return false;

		const VertexFormatDesc desc = VertexFormatDesc::FromAttribSet(v->GetAttributeSet());

		#if CHECK_VERTEX_FORMAT_MATCH

		OGL::Material *mat = static_cast<OGL::Material *>(m);
		assert(mat->m_vertexState != 0);
		assert(desc.Hash() == mat->m_vertexFormatHash);

		#endif

		const uint32_t stride = desc.bindings[0].stride;
		auto binding = CreateTempVertexBuffer(v->GetNumVerts(), stride);
		assert(binding.buffer);

		uint8_t *buffer = binding.buffer->MapRange<uint8_t>(static_cast<size_t>(binding.offset) * stride, static_cast<size_t>(binding.size) * stride, BUFFER_MAP_WRITE);

		if (buffer) {
			v->PopulateRange(desc, buffer, static_cast<size_t>(binding.size) * stride);

			// Don't flush the data to the GPU just yet.
			binding.buffer->UnmapRange(false);
		}

		CheckRenderErrors(__FUNCTION__, __LINE__);

		// Append a command to the command list
		m_drawCommandList->AddDrawBuffersCmd({ binding }, {}, m, v->GetNumVerts(), 0);

		return true;
	}

	bool RendererOGL::DrawMesh(MeshObject *mesh, Material *material)
	{
		#if CHECK_VERTEX_FORMAT_MATCH

		OGL::Material *mat = static_cast<OGL::Material *>(material);
		assert(mat->m_vertexState != 0);

		if (mat->m_vertexState) {
			const VertexFormatDesc &vfmt = m_renderStateCache->GetVertexFormatDesc(mat->m_vertexFormatHash);
			assert(vfmt.Hash() == mesh->GetFormat().Hash());
		}

		#endif

		m_drawCommandList->AddDrawMeshCmd(mesh, material);
		return true;
	}

	void RendererOGL::Draw(Span<const BufferBinding<VertexBuffer>> vtxBuffers, BufferBinding<IndexBuffer> idx, Material *material, uint32_t numElements, uint32_t instanceCount)
	{
		m_drawCommandList->AddDrawBuffersCmd(vtxBuffers, idx, material, numElements, instanceCount);
	}

	bool RendererOGL::FlushCommandBuffers()
	{
		PROFILE_SCOPED()
		if (!m_drawCommandList || m_drawCommandList->IsEmpty())
			return false;

		for (auto &buffer : m_drawUniformBuffers)
			buffer->Flush();

		// Upload all not-yet-flushed scratch buffers.
		for (auto &tmp : m_tempVtxBuffers) {
			size_t size = static_cast<size_t>(tmp.buffer->GetSize()) * tmp.buffer->GetStride();

			if (size > tmp.flushed) {
				tmp.buffer->FlushRange(tmp.flushed, size - tmp.flushed);
				tmp.flushed = size;
			}
		}

		m_drawCommandList->m_executing = true;

		for (const auto &cmd : m_drawCommandList->GetDrawCmds()) {
			if (auto *drawCmd = std::get_if<OGL::CommandList::DrawMeshCmd>(&cmd))
				m_drawCommandList->ExecuteDrawMeshCmd(*drawCmd);
			else if (auto *drawCmd = std::get_if<OGL::CommandList::DrawBuffersCmd>(&cmd))
				m_drawCommandList->ExecuteDrawBuffersCmd(*drawCmd);
			else if (auto *renderPassCmd = std::get_if<OGL::CommandList::RenderPassCmd>(&cmd))
				m_drawCommandList->ExecuteRenderPassCmd(*renderPassCmd);
			else if (auto *blitRenderTargetCmd = std::get_if<OGL::CommandList::BlitRenderTargetCmd>(&cmd))
				m_drawCommandList->ExecuteBlitRenderTargetCmd(*blitRenderTargetCmd);
			else if (auto *tsCmd = std::get_if<OGL::CommandList::TimestampCmd>(&cmd))
				m_drawCommandList->ExecuteTimestampCmd(*tsCmd);
		}

		// we don't manually reset the active vertex array after each drawcall for performance,
		// so we need to reset it here or risk stomping on state.
		glBindVertexArray(0);

		m_drawCommandList->m_executing = false;
		m_drawCommandList->Reset();

		m_stats.AddToStatCount(Stats::STAT_NUM_CMDLIST_FLUSHES, 1);
		return true;
	}

	static void stat_primitives(Stats &stats, PrimitiveType type, uint32_t count)
	{
		switch (type) {
		case POINTS:
			stats.AddToStatCount(Stats::STAT_NUM_POINTS, count);
			return;
		case LINE_STRIP:
			count -= 1; // fall-through
		case LINE_LOOP:
			stats.AddToStatCount(Stats::STAT_NUM_LINES, count);
			return;
		case LINE_SINGLE:
			stats.AddToStatCount(Stats::STAT_NUM_LINES, count / 2);
			return;
		case TRIANGLE_FAN:
		case TRIANGLE_STRIP:
			stats.AddToStatCount(Stats::STAT_NUM_TRIS, count - 2);
			return;
		case TRIANGLES:
			stats.AddToStatCount(Stats::STAT_NUM_TRIS, count / 3);
			return;
		}
	}

	void RendererOGL::RecordDrawStats(PrimitiveType pt, uint32_t numElements, uint32_t numInstances, PerfPass pass)
	{
		stat_primitives(m_stats, pt, numElements * numInstances);

		if (numInstances > 1) {
			m_stats.AddToStatCount(Stats::STAT_DRAWCALLINSTANCES, 1);
			m_stats.AddToStatCount(Stats::STAT_DRAWCALLSINSTANCED, numInstances);
		} else {
			m_stats.AddToStatCount(Stats::STAT_DRAWCALL, 1);
		}

		if (m_perfProfilingEnabled && pass != PerfPass::COUNT) {
			const size_t idx = size_t(pass);
			m_curFrameDrawCalls[idx] += 1;
			if (pt == TRIANGLES) {
				m_curFrameTris[idx] += (numElements * numInstances) / 3;
			} else if ((pt == TRIANGLE_STRIP || pt == TRIANGLE_FAN) && numElements >= 2) {
				m_curFrameTris[idx] += (numElements - 2) * numInstances;
			}
		}
	}

	void RendererOGL::EnsurePerfQueriesAllocated()
	{
		if (m_gpuQueriesAllocated || !m_gpuTimersSupported)
			return;
		for (QueryFrame &qf : m_queryFrames) {
			for (QuerySpan &sp : qf.spans) {
				GLuint ids[2] = { 0, 0 };
				glGenQueries(2, ids);
				sp.beginQuery = ids[0];
				sp.endQuery = ids[1];
			}
		}
		m_gpuQueriesAllocated = true;
	}

	void RendererOGL::SetPerfProfilingEnabled(bool enabled)
	{
		m_perfProfilingEnabled = enabled;
		if (enabled && m_gpuTimersSupported) {
			EnsurePerfQueriesAllocated();
		} else if (!enabled) {
			m_passStack.clear();
			m_activeGpuSpanIdx = -1;
			m_curQueryFrameActive = false;
			m_gpuPerfSnapshot.active = false;
		}
	}

	void RendererOGL::StartPerfSpan(PerfPass pass)
	{
		m_activeCpuStartTicks = SDL_GetPerformanceCounter();
		if (!m_curQueryFrameActive)
			return;

		QueryFrame &qf = m_queryFrames[m_queryWriteIdx];
		if (qf.spanCount < MAX_QUERY_SPANS) {
			const size_t idx = qf.spanCount++;
			QuerySpan &sp = qf.spans[idx];
			sp.pass = pass;
			m_drawCommandList->AddTimestampCmd(sp.beginQuery);
			m_activeGpuSpanIdx = int(idx);
		} else {
			m_gpuPerfSnapshot.spanOverflow = true;
			m_activeGpuSpanIdx = -1;
		}
	}

	void RendererOGL::StopPerfSpan(PerfPass pass)
	{
		const uint64_t now = SDL_GetPerformanceCounter();
		if (now >= m_activeCpuStartTicks) {
			m_curFrameCpuTicks[size_t(pass)] += (now - m_activeCpuStartTicks);
		}
		if (m_curQueryFrameActive && m_activeGpuSpanIdx >= 0) {
			QueryFrame &qf = m_queryFrames[m_queryWriteIdx];
			QuerySpan &sp = qf.spans[size_t(m_activeGpuSpanIdx)];
			m_drawCommandList->AddTimestampCmd(sp.endQuery);
			qf.lastEndQuery = sp.endQuery;
		}
		m_activeGpuSpanIdx = -1;
	}

	void RendererOGL::BeginPerfPass(PerfPass pass)
	{
		if (!m_perfProfilingEnabled)
			return;
		if (!m_passStack.empty()) {
			StopPerfSpan(m_passStack.back());
		}
		m_passStack.push_back(pass);
		StartPerfSpan(pass);
	}

	void RendererOGL::EndPerfPass(PerfPass /*pass*/)
	{
		if (!m_perfProfilingEnabled || m_passStack.empty())
			return;
		StopPerfSpan(m_passStack.back());
		m_passStack.pop_back();
		if (!m_passStack.empty()) {
			StartPerfSpan(m_passStack.back());
		}
	}

	void RendererOGL::HarvestCompletedGpuQueries()
	{
		if (!m_gpuTimersSupported || !m_gpuQueriesAllocated)
			return;

		for (QueryFrame &qf : m_queryFrames) {
			if (!qf.pending || qf.lastEndQuery == 0)
				continue;

			GLuint avail = GL_FALSE;
			glGetQueryObjectuiv(qf.lastEndQuery, GL_QUERY_RESULT_AVAILABLE, &avail);
			if (avail == GL_FALSE)
				continue;

			std::array<double, size_t(PerfPass::COUNT)> passNs{};
#ifndef PIONEER_GLES
			for (size_t i = 0; i < qf.spanCount; ++i) {
				const QuerySpan &sp = qf.spans[i];
				if (sp.beginQuery == 0 || sp.endQuery == 0)
					continue;
				GLuint64 t0 = 0, t1 = 0;
				glGetQueryObjectui64v(sp.beginQuery, GL_QUERY_RESULT, &t0);
				glGetQueryObjectui64v(sp.endQuery, GL_QUERY_RESULT, &t1);
				if (t1 >= t0) {
					passNs[size_t(sp.pass)] += double(t1 - t0);
				}
			}
#endif

			double totalMs = 0.0;
			for (size_t i = 0; i < size_t(PerfPass::COUNT); ++i) {
				const float ms = float(passNs[i] * 1e-6);
				m_gpuPerfSnapshot.passes[i].gpuMs = ms;
				totalMs += double(ms);
			}
			m_gpuPerfSnapshot.totalGpuMs = float(totalMs);
			qf.pending = false;
			qf.spanCount = 0;
			qf.lastEndQuery = 0;
		}
	}

	void RendererOGL::FinalizePerfFrame()
	{
		while (!m_passStack.empty()) {
			StopPerfSpan(m_passStack.back());
			m_passStack.pop_back();
		}

		if (m_curQueryFrameActive) {
			QueryFrame &qf = m_queryFrames[m_queryWriteIdx];
			if (qf.spanCount > 0 && qf.lastEndQuery != 0) {
				qf.pending = true;
			}
			m_curQueryFrameActive = false;
		}

		const uint64_t perfFreq = SDL_GetPerformanceFrequency();
		const double ticksToMs = (perfFreq > 0) ? (1000.0 / double(perfFreq)) : 0.0;
		for (size_t i = 0; i < size_t(PerfPass::COUNT); ++i) {
			m_gpuPerfSnapshot.passes[i].cpuMs = float(double(m_curFrameCpuTicks[i]) * ticksToMs);
			m_gpuPerfSnapshot.passes[i].drawCalls = m_curFrameDrawCalls[i];
			m_gpuPerfSnapshot.passes[i].tris = m_curFrameTris[i];
		}
		m_gpuPerfSnapshot.active = m_perfProfilingEnabled;
	}

	Material *RendererOGL::CreateMaterial(const std::string &shader, const MaterialDescriptor &d, const RenderStateDesc &stateDescriptor, const VertexFormatDesc &vfmt)
	{
		PROFILE_SCOPED()
		MaterialDescriptor desc = d;

		OGL::Material *mat = new OGL::Material;

		size_t hash = m_renderStateCache->CacheVertexDesc(vfmt);
		GLuint vao = m_renderStateCache->GetVertexArrayObject(hash);

		// Bind the vertex array before calling SetShader()
		// This ensures that the intended vertex state is active when glLinkProgram() is called,
		// which prevents a spurious recompile the first time the program is actually used.
		// (Otherwise the program is linked with an incorrect vertex state.)

		glBindVertexArray(vao);

		if (desc.lighting) {
			desc.dirLights = m_numDirLights;
		}

		mat->m_renderer = this;
		mat->m_descriptor = desc;
		mat->m_renderStateHash = m_renderStateCache->InternRenderState(stateDescriptor);
		mat->m_vertexState = vao;
		mat->m_vertexFormatHash = hash;

		OGL::Shader *s = nullptr;
		for (auto &pair : m_shaders) {
			if (pair.first == shader)
				s = pair.second;
		}

		if (!s) {
			s = new OGL::Shader(shader);
			Log::Info("Created shader {} (address={})\n", shader, (void *)s);
			CheckRenderErrors(__FUNCTION__, __LINE__);

			m_shaders.push_back({ shader, s });
		}
		mat->SetShader(s);

		CheckRenderErrors(__FUNCTION__, __LINE__);
		glBindVertexArray(0);

		return mat;
	}

	Material *RendererOGL::CloneMaterial(const Material *old, const MaterialDescriptor &descriptor, const RenderStateDesc &stateDescriptor, const VertexFormatDesc &vfmt)
	{
		OGL::Material *newMat = new OGL::Material();

		size_t hash = m_renderStateCache->CacheVertexDesc(vfmt);
		GLuint vao = m_renderStateCache->GetVertexArrayObject(hash);

		// Bind the vertex array before calling SetShader()
		// This ensures that the intended vertex state is active when glLinkProgram() is called,
		// which prevents a spurious recompile the first time the program is actually used.
		// (Otherwise the program is linked with an incorrect vertex state.)
		glBindVertexArray(vao);

		newMat->m_renderer = this;
		newMat->m_descriptor = descriptor;
		newMat->m_renderStateHash = m_renderStateCache->InternRenderState(stateDescriptor);
		newMat->m_vertexState = vao;
		newMat->m_vertexFormatHash = hash;

		const OGL::Material *material = static_cast<const OGL::Material *>(old);
		newMat->SetShader(material->m_shader);
		material->Copy(newMat);

		CheckRenderErrors(__FUNCTION__, __LINE__);
		glBindVertexArray(0);

		return newMat;
	}

	bool RendererOGL::ReloadShaders()
	{
		m_renderStateCache->SetProgram(nullptr);
		Log::Info("Reloading {} shaders...\n", m_shaders.size());
		Log::Info("Note: runtime shader reloading does not reload uniform assignments. Restart the program when making major changes.\n");
		for (auto &pair : m_shaders) {
			pair.second->Reload();
		}
		Log::Info("Done.\n");

		return true;
	}

	Texture *RendererOGL::CreateTexture(const TextureDescriptor &descriptor)
	{
		PROFILE_SCOPED()
		OGL::TextureGL *tex = new OGL::TextureGL(descriptor, m_useCompressedTextures, m_useAnisotropicFiltering ? m_anisoSamples : 0);
		m_renderStateCache->InvalidateTextures();
		return tex;
	}

	RenderTarget *RendererOGL::CreateRenderTarget(const RenderTargetDesc &desc)
	{
		PROFILE_SCOPED()
		FlushCommandBuffers();
		OGL::RenderTarget *rt = new OGL::RenderTarget(this, desc);
		CheckRenderErrors(__FUNCTION__, __LINE__);
		m_renderStateCache->SetRenderTarget(rt);

		if (desc.colorFormat != TEXTURE_NONE) {
			Graphics::TextureDescriptor cdesc(
				desc.colorFormat,
				vector3f(desc.width, desc.height, 0.0f),
				vector2f(desc.width, desc.height),
				LINEAR_CLAMP,
				false,
				false,
				false,
				0, Graphics::TEXTURE_2D);
			OGL::TextureGL *colorTex = new OGL::TextureGL(cdesc, false, 0, desc.numSamples);
			rt->SetColorTexture(colorTex);
			CHECKERRORS();
		}
		if (desc.depthFormat != TEXTURE_NONE) {
			if (desc.allowDepthTexture) {
				Graphics::TextureDescriptor ddesc(
					TEXTURE_DEPTH,
					vector3f(desc.width, desc.height, 0.0f),
					vector2f(desc.width, desc.height),
					LINEAR_CLAMP,
					false,
					false,
					false,
					0, Graphics::TEXTURE_2D);
				OGL::TextureGL *depthTex = new OGL::TextureGL(ddesc, false, 0, desc.numSamples);
				rt->SetDepthTexture(depthTex);
				CHECKERRORS();
			} else {
				rt->CreateDepthRenderbuffer();
			}
		}

		CheckRenderErrors(__FUNCTION__, __LINE__);

		if (desc.colorFormat != TEXTURE_NONE && desc.depthFormat != TEXTURE_NONE && !rt->CheckStatus()) {
			GLuint status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
			Log::Error("Unable to create complete render target. (Error: {})\n"
					   "Does your graphics driver support multisample anti-aliasing?\n"
					   "If this issue persists, try setting AntiAliasingMode=0 in your config file.\n",
				gl_framebuffer_error_to_string(status));
		}

		// Rebind the active render target
		m_renderStateCache->SetRenderTarget(m_activeRenderTarget);
		m_renderStateCache->InvalidateTextures();

		return rt;
	}

	VertexBuffer *RendererOGL::CreateVertexBuffer(BufferUsage usage, uint32_t numVertices, uint32_t stride)
	{
		m_stats.AddToStatCount(Stats::STAT_CREATE_BUFFER, 1);
		return new OGL::VertexBuffer(usage, numVertices, stride);
	}

	IndexBuffer *RendererOGL::CreateIndexBuffer(Uint32 size, BufferUsage usage, IndexBufferSize el)
	{
		m_stats.AddToStatCount(Stats::STAT_CREATE_BUFFER, 1);
		return new OGL::IndexBuffer(size, usage, el);
	}

	UniformBuffer *RendererOGL::CreateUniformBuffer(Uint32 size, BufferUsage usage)
	{
		m_stats.AddToStatCount(Stats::STAT_CREATE_BUFFER, 1);
		return new OGL::UniformBuffer(size, usage);
	}

	MeshObject *RendererOGL::CreateMeshObject(const VertexFormatDesc &desc, VertexBuffer *v, IndexBuffer *i)
	{
		m_stats.AddToStatCount(Stats::STAT_CREATE_BUFFER, 1);
		return new OGL::MeshObject(desc, v, i);
	}

	MeshObject *RendererOGL::CreateMeshObjectFromArray(const VertexArray *vertexArray, IndexBuffer *indexBuffer, BufferUsage usage)
	{
		VertexFormatDesc desc = VertexFormatDesc::FromAttribSet(vertexArray->GetAttributeSet());

		Graphics::VertexBuffer *vertexBuffer = CreateVertexBuffer(usage, vertexArray->GetNumVerts(), desc.bindings[0].stride);
		vertexArray->Populate(vertexBuffer);

		return CreateMeshObject(desc, vertexBuffer, indexBuffer);
	}

	BufferBinding<VertexBuffer> RendererOGL::CreateTempVertexBuffer(uint32_t size, uint32_t stride)
	{
		PROFILE_SCOPED()

		// Find a buffer matching our stride with enough free space
		auto iter = std::find_if(m_tempVtxBuffers.begin(), m_tempVtxBuffers.end(), [&](TempBuffer<VertexBuffer> &a) {
			uint32_t freeSize = a.buffer->GetCapacity() - a.buffer->GetSize();
			return a.buffer->GetStride() == stride && freeSize >= size;
		});

		// If we don't have one, make one
		if (iter == m_tempVtxBuffers.end()) {
			uint32_t numVertices = std::max(size, DYNAMIC_DRAW_BUFFER_SIZE / stride);
			VertexBuffer *vb = CreateVertexBuffer(BUFFER_USAGE_DYNAMIC, numVertices, stride);
			CheckRenderErrors(__FUNCTION__, __LINE__);

			vb->SetVertexCount(0);
			m_tempVtxBuffers.emplace_back(TempBuffer<VertexBuffer>{ std::unique_ptr<VertexBuffer>(vb), 0U });

			GetStats().AddToStatCount(Stats::STAT_CREATE_BUFFER, 1);
			GetStats().AddToStatCount(Stats::STAT_DYNAMIC_DRAW_BUFFER_CREATED, 1);
			iter = m_tempVtxBuffers.end() - 1;
		}

		uint32_t start = iter->buffer->GetSize();
		iter->buffer->SetVertexCount(start + size);

		return BufferBinding<VertexBuffer> { iter->buffer.get(), start, size };
	}

	const BufferBinding<UniformBuffer> &RendererOGL::GetLightUniformBuffer()
	{
		return m_lightUniformBuffer;
	}

	const BufferBinding<UniformBuffer> &RendererOGL::GetSpotLightUniformBuffer()
	{
		if (m_spotLightUniformBuffer.buffer == nullptr) {
			auto spotData = GetDrawUniformBuffer(sizeof(SpotLightUBO))->Allocate<SpotLightUBO>(m_spotLightUniformBuffer);
			assert(spotData.isValid());
			*spotData.data() = {};
		}
		return m_spotLightUniformBuffer;
	}

	OGL::UniformLinearBuffer *RendererOGL::GetDrawUniformBuffer(Uint32 size)
	{
		for (auto &buffer : m_drawUniformBuffers)
			if (buffer->FreeSize() >= size)
				return buffer.get();

		auto *buffer = new OGL::UniformLinearBuffer(1 << 20);
		m_drawUniformBuffers.emplace_back(buffer);
		return buffer;
	}

	const RenderStateDesc &RendererOGL::GetMaterialRenderState(const Graphics::Material *m)
	{
		return m_renderStateCache->GetRenderState(m->m_renderStateHash);
	}

	bool RendererOGL::Screendump(ScreendumpState &sd)
	{
		int w, h;
		SDL_GetWindowSize(m_window, &w, &h);
		sd.width = w;
		sd.height = h;
		sd.bpp = 3;

		sd.stride = (sd.bpp * sd.width);

		sd.pixels.reset(new Uint8[sd.stride * sd.height]);

		glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
#ifdef PIONEER_GLES
		glReadBuffer(GL_BACK);
#else
		glReadBuffer(GL_FRONT);
#endif
		glReadPixels(0, 0, sd.width, sd.height, GL_RGB, GL_UNSIGNED_BYTE, sd.pixels.get());
		glFinish();

		// this might harmlessly error if we're in a single buffered mode,
		// however in double buffered mode it makes the window in window screens
		// such as ones that show the ship within a menu (F3) work correctly
		// as GL_BACK is the default.
		glReadBuffer(GL_BACK);
		return true;
	}

	int RendererOGL::GetMaxTextureSize() const
	{
		GLint maxSize = 4096;
		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
		return std::max<int>(maxSize, 2048);
	}

	bool RendererOGL::ScreendumpRenderTarget(RenderTarget *rt, ScreendumpState &sd)
	{
		if (!rt)
			return false;

		FlushCommandBuffers();

		const RenderTargetDesc &desc = rt->GetDesc();
		sd.width = desc.width;
		sd.height = desc.height;
		sd.bpp = 3;
		sd.stride = sd.bpp * sd.width;
		sd.pixels.reset(new Uint8[sd.stride * sd.height]);

		OGL::RenderTarget *oglRT = static_cast<OGL::RenderTarget *>(rt);
		oglRT->Bind(OGL::RenderTarget::READ);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadBuffer(GL_COLOR_ATTACHMENT0);
		glReadPixels(0, 0, sd.width, sd.height, GL_RGB, GL_UNSIGNED_BYTE, sd.pixels.get());
		glFinish();
		oglRT->Unbind(OGL::RenderTarget::READ);
		glReadBuffer(GL_BACK);

		if (m_activeRenderTarget) {
			m_activeRenderTarget->Bind(OGL::RenderTarget::READ);
		}
		return true;
	}

} // namespace Graphics
