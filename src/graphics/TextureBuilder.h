// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _TEXTUREBUILDER_H
#define _TEXTUREBUILDER_H

#include "Renderer.h"
#include <SDLWrappers.h>
#include <SDL_mutex.h>
#include "Texture.h"
#include <string>

#include "PicoDDS/PicoDDS.h"

namespace Graphics {

	class TextureBuilder {
	public:
		TextureBuilder(const SDLSurfacePtr &surface, TextureSampleMode sampleMode = LINEAR_CLAMP,
			bool generateMipmaps = false, bool potExtend = false, bool forceRGBA = true, bool compressTextures = true, bool anisoFiltering = true);
		TextureBuilder(const std::string &filename, TextureSampleMode sampleMode = LINEAR_CLAMP,
			bool generateMipmaps = false, bool potExtend = false, bool forceRGBA = true, bool compressTextures = true, bool anisoFiltering = true,
			TextureType textureType = TEXTURE_2D, const size_t layers = 1);
		TextureBuilder(const std::vector<std::string> &filenames, TextureSampleMode sampleMode = LINEAR_CLAMP,
			bool generateMipmaps = false, bool potExtend = false, bool forceRGBA = true, bool compressTextures = true, bool anisoFiltering = true,
			TextureType textureType = TEXTURE_2D, const size_t layers = 1);
		~TextureBuilder();

		static void Init();

		// convenience constructors for common texture types
		static TextureBuilder Model(const std::string &filename)
		{
			return TextureBuilder(filename, LINEAR_REPEAT, true, false, false, true, true);
		}
		static TextureBuilder Normal(const std::string &filename)
		{
			return TextureBuilder(filename, LINEAR_REPEAT, true, false, false, false, true);
		}
		static TextureBuilder Billboard(const std::string &filename)
		{
			return TextureBuilder(filename, LINEAR_CLAMP, true, false, false, true, false);
		}
		static TextureBuilder UI(const std::string &filename)
		{
			return TextureBuilder(filename, LINEAR_CLAMP, false, true, true, false, false);
		}
		static TextureBuilder Decal(const std::string &filename)
		{
			return TextureBuilder(filename, LINEAR_CLAMP, true, true, false, true, true);
		}
		static TextureBuilder Raw(const std::string &filename)
		{
			return TextureBuilder(filename, NEAREST_REPEAT, false, false, false, false, false);
		}
		static TextureBuilder Cube(const std::string &filename)
		{
			return TextureBuilder(filename, LINEAR_CLAMP, true, true, false, true, false, TEXTURE_CUBE_MAP);
		}
		static TextureBuilder LookUpTable(const std::string &filename)
		{
			return TextureBuilder(filename, NEAREST_CLAMP, false, true, true, false, false);
		}
		static TextureBuilder Array(const std::vector<std::string> &filenames, const size_t layers)
		{
			return TextureBuilder(filenames, LINEAR_REPEAT, true, true, false, true, true, TEXTURE_2D_ARRAY, layers);
		}

		const TextureDescriptor &GetDescriptor()
		{
			PrepareSurface();
			return m_descriptor;
		}

		Texture *GetOrCreateTexture(Renderer *r, const std::string &type)
		{
			if (m_filenames.empty()) {
				return CreateTexture(r);
			}
			SDL_LockMutex(m_textureLock);
			Texture *t = r->GetCachedTexture(type, m_filenames.front());
			if (t) {
				SDL_UnlockMutex(m_textureLock);
				return t;
			}
			t = CreateTexture(r);
			r->AddCachedTexture(type, m_filenames.front(), t);
			SDL_UnlockMutex(m_textureLock);
			return t;
		}

		//commonly used dummy textures
		static Texture *GetWhiteTexture(Renderer *);
		static Texture *GetTransparentTexture(Renderer *);

	private:
		struct KtxAstcImage {
			uint32_t width = 0;
			uint32_t height = 0;
			uint32_t numMipMaps = 0;
			std::vector<uint8_t> data;
			bool valid = false;
		};

		SDLSurfacePtr m_surface;
		std::vector<SDLSurfacePtr> m_cubemap;
		PicoDDS::DDSImage m_dds;
		KtxAstcImage m_ktx;
		std::vector<PicoDDS::DDSImage> m_ddsarray;
		std::vector<std::string> m_filenames;

		TextureSampleMode m_sampleMode;
		bool m_generateMipmaps;

		bool m_potExtend;
		bool m_forceRGBA;
		bool m_compressTextures;
		bool m_anisotropicFiltering;
		TextureType m_textureType;
		size_t m_layers;

		TextureDescriptor m_descriptor;

		Texture *CreateTexture(Renderer *r)
		{
			const TextureDescriptor &desc = GetDescriptor();
			if (!r->SupportsCompressedTextures() && (desc.format == TEXTURE_DXT1 || desc.format == TEXTURE_DXT5)) {
				TextureDescriptor rgbaDesc(
					TEXTURE_RGBA_8888,
					desc.dataSize,
					desc.texSize,
					desc.sampleMode,
					true,  // generateMipmaps
					false, // allowCompression
					desc.useAnisotropicFiltering,
					0,
					desc.type);
				Texture *t = r->CreateTexture(rgbaDesc);
				UpdateTextureDecodedDXT(t);
				return t;
			}
			Texture *t = r->CreateTexture(desc);
			UpdateTexture(t);
			return t;
		}

		void UpdateTexture(Texture *texture); // XXX pass src/dest rectangles
		void UpdateTextureDecodedDXT(Texture *texture);
		void PrepareSurface();
		bool m_prepared;

		void LoadSurface();
		void LoadDDS();
		bool LoadKtxAstc(const std::string &ktxFilename);

		static SDL_mutex *m_textureLock;
	};

} // namespace Graphics

#endif
