// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "TextureBuilder.h"
#include "FileSystem.h"
#include "MathUtil.h"
#include "profiler/Profiler.h"
#include "utils.h"
#include <SDL_image.h>
#include <SDL_rwops.h>
#include <algorithm>
#include <sstream>

namespace Graphics {

	//static
	SDL_mutex *TextureBuilder::m_textureLock = nullptr;

	TextureBuilder::TextureBuilder(const SDLSurfacePtr &surface, TextureSampleMode sampleMode, bool generateMipmaps, bool potExtend, bool forceRGBA, bool compressTextures, bool anisoFiltering) :
		m_surface(surface),
		m_sampleMode(sampleMode),
		m_generateMipmaps(generateMipmaps),
		m_potExtend(potExtend),
		m_forceRGBA(forceRGBA),
		m_compressTextures(compressTextures),
		m_anisotropicFiltering(anisoFiltering),
		m_textureType(TEXTURE_2D),
		m_layers(1),
		m_prepared(false)
	{
	}

	TextureBuilder::TextureBuilder(const std::string &filename, TextureSampleMode sampleMode, bool generateMipmaps, bool potExtend, bool forceRGBA, bool compressTextures, bool anisoFiltering, TextureType textureType, const size_t layers) :
		m_sampleMode(sampleMode),
		m_generateMipmaps(generateMipmaps),
		m_potExtend(potExtend),
		m_forceRGBA(forceRGBA),
		m_compressTextures(compressTextures),
		m_anisotropicFiltering(anisoFiltering),
		m_textureType(textureType),
		m_layers(layers),
		m_prepared(false)
	{
		m_filenames.push_back(filename);
	}

	TextureBuilder::TextureBuilder(const std::vector<std::string> &filenames, TextureSampleMode sampleMode, bool generateMipmaps, bool potExtend, bool forceRGBA, bool compressTextures, bool anisoFiltering, TextureType textureType, const size_t layers) :
		m_filenames(filenames),
		m_sampleMode(sampleMode),
		m_generateMipmaps(generateMipmaps),
		m_potExtend(potExtend),
		m_forceRGBA(forceRGBA),
		m_compressTextures(compressTextures),
		m_anisotropicFiltering(anisoFiltering),
		m_textureType(textureType),
		m_layers(layers),
		m_prepared(false)
	{
		assert(!m_filenames.empty());
	}

	TextureBuilder::~TextureBuilder()
	{
	}

	void TextureBuilder::Init()
	{
		m_textureLock = SDL_CreateMutex();
	}

// RGBA and RGBpixel format for converting textures
// XXX little-endian. if we ever have a port to a big-endian arch, invert shift and mask
#if SDL_BYTEORDER != SDL_LIL_ENDIAN
#error "SDL surface pixel formats are endian-specific"
#endif
	static SDL_PixelFormat pixelFormatRGBA = {
		0,									// format#
		0,									// palette
		32,									// bits per pixel
		4,									// bytes per pixel
		{ 0, 0 },							// padding
		0xff, 0xff00, 0xff0000, 0xff000000, // RGBA mask
		0, 0, 0, 0,							// RGBA loss
		24, 16, 8, 0,						// RGBA shift
		0,									// colour key
		0									// alpha
	};

	static SDL_PixelFormat pixelFormatRGB = {
		0,						   // format#
		0,						   // palette
		24,						   // bits per pixel
		3,						   // bytes per pixel
		{ 0, 0 },				   // padding
		0xff, 0xff00, 0xff0000, 0, // RGBA mask
		0, 0, 0, 0,				   // RGBA loss
		16, 8, 0, 0,			   // RGBA shift
		0,						   // colour key
		0						   // alpha
	};

	static inline bool GetTargetFormat(const SDL_PixelFormat *sourcePixelFormat, TextureFormat *targetTextureFormat, SDL_PixelFormat **targetPixelFormat, bool forceRGBA)
	{
		if (!forceRGBA && sourcePixelFormat->BytesPerPixel == pixelFormatRGB.BytesPerPixel &&
			sourcePixelFormat->Rmask == pixelFormatRGB.Rmask && sourcePixelFormat->Bmask == pixelFormatRGB.Bmask && sourcePixelFormat->Gmask == pixelFormatRGB.Gmask) {
			*targetTextureFormat = TEXTURE_RGB_888;
			*targetPixelFormat = &pixelFormatRGB;
			return true;
		}

		if (sourcePixelFormat->BytesPerPixel == pixelFormatRGBA.BytesPerPixel &&
			sourcePixelFormat->Rmask == pixelFormatRGBA.Rmask && sourcePixelFormat->Bmask == pixelFormatRGBA.Bmask && sourcePixelFormat->Gmask == pixelFormatRGBA.Gmask) {
			*targetTextureFormat = TEXTURE_RGBA_8888;
			*targetPixelFormat = &pixelFormatRGBA;
			return true;
		}

		if (!forceRGBA && sourcePixelFormat->BytesPerPixel == 3) {
			*targetTextureFormat = TEXTURE_RGB_888;
			*targetPixelFormat = &pixelFormatRGB;
			return false;
		}

		*targetTextureFormat = TEXTURE_RGBA_8888;
		*targetPixelFormat = &pixelFormatRGBA;
		return false;
	}

	void TextureBuilder::PrepareSurface()
	{
		PROFILE_SCOPED()
		if (m_prepared) return;

		if (!m_surface && !m_filenames.empty()) {
			std::string filename = m_filenames.front();
			std::transform(filename.begin(), filename.end(), filename.begin(), ::tolower);
#ifdef PIONEER_GLES
			if (m_textureType == TEXTURE_2D && LoadKtxAstc(m_filenames.front() + ".ktx")) {
				m_descriptor = TextureDescriptor(
					TEXTURE_ASTC_6x6,
					vector3f(m_ktx.width, m_ktx.height, m_layers),
					vector2f(1.0f, 1.0f),
					m_sampleMode, m_generateMipmaps, true, m_anisotropicFiltering, m_ktx.numMipMaps, m_textureType);
				m_prepared = true;
				return;
			}
#endif
			if (ends_with_ci(filename, ".dds")) {
				LoadDDS();
			} else {
				LoadSurface();
			}
		}

		TextureFormat targetTextureFormat;
		// initialize actualWidth to 1 to avoid divide-by-zero in case we fail to set the values somehow
		uint32_t virtualWidth = 0, actualWidth = 1, virtualHeight = 0, actualHeight = 1;
		uint32_t numberOfMipMaps = 0, numberOfImages = 1;
		if (m_surface) {
			SDL_PixelFormat *targetPixelFormat;
			bool needConvert = !GetTargetFormat(m_surface->format, &targetTextureFormat, &targetPixelFormat, m_forceRGBA);

			if (needConvert) {
				if (m_textureType == TEXTURE_2D) {
					SDL_Surface *s = SDL_ConvertSurface(m_surface.Get(), targetPixelFormat, SDL_SWSURFACE);
					m_surface = SDLSurfacePtr::WrapNew(s);
				} else if (m_textureType == TEXTURE_CUBE_MAP) {
					assert(m_cubemap.size() == 6);
					for (unsigned int i = 0; i < 6; ++i) {
						SDL_Surface *s = SDL_ConvertSurface(m_cubemap[i].Get(), targetPixelFormat, SDL_SWSURFACE);
						m_cubemap[i] = SDLSurfacePtr::WrapNew(s);
					}
				} else {
					// Unknown texture type
					assert(0);
				}
			}

			virtualWidth = actualWidth = m_surface->w;
			virtualHeight = actualHeight = m_surface->h;

			if (m_potExtend) {
				// extend to power-of-two if necessary
				actualWidth = ceil_pow2(m_surface->w);
				actualHeight = ceil_pow2(m_surface->h);
				if (actualWidth != virtualWidth || actualHeight != virtualHeight) {
					if (m_textureType == TEXTURE_2D) {
						SDL_Surface *s = SDL_CreateRGBSurface(SDL_SWSURFACE, actualWidth, actualHeight, targetPixelFormat->BitsPerPixel,
							targetPixelFormat->Rmask, targetPixelFormat->Gmask, targetPixelFormat->Bmask, targetPixelFormat->Amask);
						SDL_SetSurfaceBlendMode(m_surface.Get(), SDL_BLENDMODE_NONE);
						SDL_BlitSurface(m_surface.Get(), 0, s, 0);

						m_surface = SDLSurfacePtr::WrapNew(s);
					} else if (m_textureType == TEXTURE_CUBE_MAP) {
						assert(m_cubemap.size() == 6);
						for (unsigned int i = 0; i < 6; ++i) {
							SDL_Surface *s = SDL_CreateRGBSurface(SDL_SWSURFACE, actualWidth, actualHeight, targetPixelFormat->BitsPerPixel,
								targetPixelFormat->Rmask, targetPixelFormat->Gmask, targetPixelFormat->Bmask, targetPixelFormat->Amask);
							SDL_SetSurfaceBlendMode(m_cubemap[i].Get(), SDL_BLENDMODE_NONE);
							SDL_BlitSurface(m_cubemap[i].Get(), 0, s, 0);
							m_cubemap[i] = SDLSurfacePtr::WrapNew(s);
						}
					} else {
						assert(0);
					}
				}
			} else if (!m_filenames.front().empty()) {
				// power-of-two check
				unsigned long width = ceil_pow2(m_surface->w);
				unsigned long height = ceil_pow2(m_surface->h);

				if (width != virtualWidth || height != virtualHeight)
					Output("WARNING: texture '%s' is not power-of-two and may not display correctly\n", m_filenames.front().c_str());
			}
		} else {
			if (m_textureType != TEXTURE_2D_ARRAY) {
				switch (m_dds.GetTextureFormat()) {
				case PicoDDS::FORMAT_DXT1: targetTextureFormat = TEXTURE_DXT1; break;
				case PicoDDS::FORMAT_DXT5: targetTextureFormat = TEXTURE_DXT5; break;
				default:
					Output("ERROR: DDS texture with invalid format '%s' (only DXT1 and DXT5 are supported)\n", m_filenames.front().c_str());
					assert(false);
					return;
				}

				virtualWidth = actualWidth = m_dds.imgdata_.width;
				virtualHeight = actualHeight = m_dds.imgdata_.height;
				numberOfMipMaps = m_dds.imgdata_.numMipMaps;
				numberOfImages = m_dds.imgdata_.numImages;
				if (m_textureType == TEXTURE_CUBE_MAP) {
					// Cube map must be fully defined (6 images) to be used correctly
					assert(numberOfImages == 6);
				}
			} else if (m_textureType == TEXTURE_2D_ARRAY) {
				assert(m_ddsarray.size() == m_layers);
				assert(m_layers > 0);
				switch (m_ddsarray[0].GetTextureFormat()) {
				case PicoDDS::FORMAT_DXT1: targetTextureFormat = TEXTURE_DXT1; break;
				case PicoDDS::FORMAT_DXT5: targetTextureFormat = TEXTURE_DXT5; break;
				default:
					Output("ERROR: DDS texture with invalid format '%s' (only DXT1 and DXT5 are supported)\n", m_filenames.front().c_str());
					assert(false);
					return;
				}
				for (size_t i = 0; i < m_layers; i++) {
					const PicoDDS::DDSImage &dds = m_ddsarray[0];
					virtualWidth = actualWidth = dds.imgdata_.width;
					virtualHeight = actualHeight = dds.imgdata_.height;
					numberOfMipMaps = dds.imgdata_.numMipMaps;
					numberOfImages += dds.imgdata_.numImages;
				}
				assert((numberOfImages - 1) == m_layers);
			} else {
				Output("ERROR: unexpected texture type");
				abort();
			}
		}

		m_descriptor = TextureDescriptor(
			targetTextureFormat,
			vector3f(actualWidth, actualHeight, m_layers),
			vector2f(float(virtualWidth) / float(actualWidth), float(virtualHeight) / float(actualHeight)),
			m_sampleMode, m_generateMipmaps, m_compressTextures, m_anisotropicFiltering, numberOfMipMaps, m_textureType);

		m_prepared = true;
	}

	static size_t LoadDDSFromFile(const std::string &filename, PicoDDS::DDSImage &dds)
	{
		RefCountedPtr<FileSystem::FileData> filedata = FileSystem::gameDataFiles.ReadFile(filename);
		if (!filedata) {
			Output("LoadDDSFromFile: %s: could not read file\n", filename.c_str());
			return 0;
		}

		// read the dds file
		const size_t sizeRead = dds.Read(filedata->GetData(), filedata->GetSize());
		return sizeRead;
	}

	void TextureBuilder::LoadSurface()
	{
		PROFILE_SCOPED()
		assert(!m_surface);

		SDLSurfacePtr s;
		if (m_textureType == TEXTURE_2D) {
			s = LoadSurfaceFromFile(m_filenames.front());
			if (!s) {
				s = LoadSurfaceFromFile("textures/unknown.png");
			}
		} else if (m_textureType == TEXTURE_CUBE_MAP) {
			Output("LoadSurface: %s: cannot load non-DDS cubemaps\n", m_filenames.front().c_str());
		} else if (m_textureType == TEXTURE_2D_ARRAY) {
			Output("LoadSurface: %s: cannot load non-DDS texture array files\n", m_filenames.front().c_str());
		}

		// XXX if we can't load the fallback texture, then what?
		assert(s);
		m_surface = s;
	}

	void TextureBuilder::LoadDDS()
	{
		PROFILE_SCOPED()
		assert(!m_surface);
		assert(!m_dds.headerdone_);
		if (m_textureType != TEXTURE_2D_ARRAY) {
			LoadDDSFromFile(m_filenames.front(), m_dds);

			if (!m_dds.headerdone_) {
				m_surface = LoadSurfaceFromFile("textures/unknown.png");
			}
		} else if (m_textureType == TEXTURE_2D_ARRAY) {
			m_ddsarray.clear();
			const size_t layers = m_layers;
			m_ddsarray.resize(layers);

			for (size_t i = 0; i < layers; i++) {
				PiVerify(LoadDDSFromFile(m_filenames[i], m_ddsarray[i]));
			}
		}
		// XXX if we can't load the fallback texture, then what?
	}

	bool TextureBuilder::LoadKtxAstc(const std::string &ktxFilename)
	{
		if (!FileSystem::gameDataFiles.Lookup(ktxFilename).IsFile())
			return false;
		RefCountedPtr<FileSystem::FileData> filedata = FileSystem::gameDataFiles.ReadFile(ktxFilename);
		if (!filedata || filedata->GetSize() < 64)
			return false;

		const uint8_t *buf = reinterpret_cast<const uint8_t *>(filedata->GetData());
		const size_t totalSize = filedata->GetSize();

		static const uint8_t kKtx1Magic[12] = { 0xAB, 0x4B, 0x54, 0x58, 0x20, 0x31, 0x31, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A };
		if (memcmp(buf, kKtx1Magic, 12) != 0)
			return false;

		auto readU32 = [&](size_t off) -> uint32_t {
			uint32_t v = 0;
			memcpy(&v, buf + off, 4);
			return v;
		};

		const uint32_t endianness = readU32(12);
		if (endianness != 0x04030201u)
			return false;

		const uint32_t glInternalFormat = readU32(28);
		const uint32_t pixelWidth = readU32(36);
		const uint32_t pixelHeight = readU32(40);
		const uint32_t numberOfFaces = readU32(52);
		const uint32_t numMipLevels = readU32(56);
		const uint32_t kvBytes = readU32(60);

		// 0x93B4 == GL_COMPRESSED_RGBA_ASTC_6x6_KHR
		if (glInternalFormat != 0x93B4u || pixelWidth == 0 || pixelHeight == 0 || numberOfFaces != 1 || numMipLevels == 0)
			return false;

		size_t offset = 64 + kvBytes;
		if (offset > totalSize)
			return false;

		std::vector<uint8_t> packed;
		packed.reserve(totalSize - offset);
		for (uint32_t i = 0; i < numMipLevels; ++i) {
			if (offset + 4 > totalSize)
				return false;
			const uint32_t imageSize = readU32(offset);
			offset += 4;
			if (imageSize == 0 || offset + imageSize > totalSize)
				return false;
			packed.insert(packed.end(), buf + offset, buf + offset + imageSize);
			offset += imageSize;
			const size_t pad = (3u - ((imageSize + 3u) % 4u));
			offset += pad;
		}

		m_ktx.width = pixelWidth;
		m_ktx.height = pixelHeight;
		m_ktx.numMipMaps = numMipLevels;
		m_ktx.data = std::move(packed);
		m_ktx.valid = true;
		return true;
	}

	void TextureBuilder::UpdateTexture(Texture *texture)
	{
		if (m_ktx.valid) {
			if (texture->GetDescriptor().type == TEXTURE_2D && m_textureType == TEXTURE_2D) {
				texture->Update(m_ktx.data.data(), vector3f(m_ktx.width, m_ktx.height, 0.0f), TEXTURE_ASTC_6x6, m_ktx.numMipMaps);
			}
			return;
		}
		if (m_surface) {
			if (texture->GetDescriptor().type == TEXTURE_2D && m_textureType == TEXTURE_2D) {
				texture->Update(m_surface->pixels, vector3f(m_surface->w, m_surface->h, 0.0f), m_descriptor.format, 0);
			} else if (texture->GetDescriptor().type == TEXTURE_CUBE_MAP && m_textureType == TEXTURE_CUBE_MAP) {
				assert(m_cubemap.size() == 6);
				TextureCubeData tcd;
				// Sequence of cube map face storage: +X -X +Y -Y -Z +Z
				tcd.posX = m_cubemap[0]->pixels;
				tcd.negX = m_cubemap[1]->pixels;
				tcd.posY = m_cubemap[2]->pixels;
				tcd.negY = m_cubemap[3]->pixels;
				tcd.posZ = m_cubemap[4]->pixels;
				tcd.negZ = m_cubemap[5]->pixels;
				texture->Update(tcd, vector3f(m_cubemap[0]->w, m_cubemap[0]->h, 0.0f), m_descriptor.format, 0);
			} else {
				// Given texture and current texture don't have the same type!
				assert(0);
			}
		} else if (m_dds.headerdone_) {
			assert(m_dds.headerdone_);
			assert(m_descriptor.format == TEXTURE_DXT1 || m_descriptor.format == TEXTURE_DXT5);
			if (texture->GetDescriptor().type == TEXTURE_2D && m_textureType == TEXTURE_2D) {
				texture->Update(m_dds.imgdata_.imgData, vector3f(m_dds.imgdata_.width, m_dds.imgdata_.height, 0.0f), m_descriptor.format, m_dds.imgdata_.numMipMaps);
			} else if (texture->GetDescriptor().type == TEXTURE_CUBE_MAP && m_textureType == TEXTURE_CUBE_MAP) {
				TextureCubeData tcd;
				// Size in bytes of each cube map face
				size_t face_size = m_dds.imgdata_.size / m_dds.imgdata_.numImages;
				// Sequence of cube map face storage: +X -X +Y -Y +Z -Z
				tcd.posX = static_cast<void *>(m_dds.imgdata_.imgData + (0 * face_size));
				tcd.negX = static_cast<void *>(m_dds.imgdata_.imgData + (1 * face_size));
				tcd.posY = static_cast<void *>(m_dds.imgdata_.imgData + (2 * face_size));
				tcd.negY = static_cast<void *>(m_dds.imgdata_.imgData + (3 * face_size));
				tcd.posZ = static_cast<void *>(m_dds.imgdata_.imgData + (4 * face_size));
				tcd.negZ = static_cast<void *>(m_dds.imgdata_.imgData + (5 * face_size));
				texture->Update(tcd, vector3f(m_dds.imgdata_.width, m_dds.imgdata_.height, 0.0f), m_descriptor.format, m_dds.imgdata_.numMipMaps);
			} else {
				// Given texture and current texture don't have the same type!
				assert(0);
			}
		} else if (!m_ddsarray.empty()) {
			// texture array
			assert(m_textureType == TEXTURE_2D_ARRAY);
			const TextureDescriptor &desc = texture->GetDescriptor();
			// virtual void Update(const vecDataPtr &data, const vector3f &dataSize, const TextureFormat format, const unsigned int numMips = 0) = 0;
			Texture::vecDataPtr dataPtrs;
			dataPtrs.reserve(m_layers);
			for (size_t i = 0; i < m_layers; i++) {
				dataPtrs.push_back(m_ddsarray[i].imgdata_.imgData);
			}
			texture->Update(dataPtrs, desc.dataSize, desc.format, desc.numberOfMipMaps);
		}
	}

	namespace {
		static void DecodeRGB565(uint16_t c, uint8_t &r, uint8_t &g, uint8_t &b)
		{
			uint8_t r5 = (c >> 11) & 0x1F;
			uint8_t g6 = (c >> 5) & 0x3F;
			uint8_t b5 = c & 0x1F;
			r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
			g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
			b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
		}

		static void DecodeDXT1Block(const uint8_t *blk, uint8_t outRGBA[4][4][4])
		{
			uint16_t c0 = uint16_t(blk[0]) | (uint16_t(blk[1]) << 8);
			uint16_t c1 = uint16_t(blk[2]) | (uint16_t(blk[3]) << 8);
			uint8_t pal[4][4];
			DecodeRGB565(c0, pal[0][0], pal[0][1], pal[0][2]); pal[0][3] = 255;
			DecodeRGB565(c1, pal[1][0], pal[1][1], pal[1][2]); pal[1][3] = 255;
			if (c0 > c1) {
				for (int ch = 0; ch < 3; ++ch) {
					pal[2][ch] = static_cast<uint8_t>((2 * pal[0][ch] + pal[1][ch]) / 3);
					pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2 * pal[1][ch]) / 3);
				}
				pal[2][3] = 255;
				pal[3][3] = 255;
			} else {
				for (int ch = 0; ch < 3; ++ch) {
					pal[2][ch] = static_cast<uint8_t>((pal[0][ch] + pal[1][ch]) / 2);
					pal[3][ch] = 0;
				}
				pal[2][3] = 255;
				pal[3][3] = 0;
			}
			uint32_t bits = uint32_t(blk[4]) | (uint32_t(blk[5]) << 8) | (uint32_t(blk[6]) << 16) | (uint32_t(blk[7]) << 24);
			for (int py = 0; py < 4; ++py) {
				for (int px = 0; px < 4; ++px) {
					uint32_t idx = (bits >> (2 * (py * 4 + px))) & 0x3;
					outRGBA[py][px][0] = pal[idx][0];
					outRGBA[py][px][1] = pal[idx][1];
					outRGBA[py][px][2] = pal[idx][2];
					outRGBA[py][px][3] = pal[idx][3];
				}
			}
		}

		static void DecodeDXT5Block(const uint8_t *blk, uint8_t outRGBA[4][4][4])
		{
			uint8_t a0 = blk[0];
			uint8_t a1 = blk[1];
			uint8_t apal[8];
			apal[0] = a0;
			apal[1] = a1;
			if (a0 > a1) {
				for (int i = 1; i <= 6; ++i)
					apal[i + 1] = static_cast<uint8_t>(((7 - i) * a0 + i * a1) / 7);
			} else {
				for (int i = 1; i <= 4; ++i)
					apal[i + 1] = static_cast<uint8_t>(((5 - i) * a0 + i * a1) / 5);
				apal[6] = 0;
				apal[7] = 255;
			}
			uint64_t abits = 0;
			for (int i = 0; i < 6; ++i)
				abits |= uint64_t(blk[2 + i]) << (8 * i);

			DecodeDXT1Block(blk + 8, outRGBA);
			for (int py = 0; py < 4; ++py) {
				for (int px = 0; px < 4; ++px) {
					uint32_t aidx = static_cast<uint32_t>((abits >> (3 * (py * 4 + px))) & 0x7);
					outRGBA[py][px][3] = apal[aidx];
				}
			}
		}

		static std::vector<uint8_t> DecodeDXTToRGBA8(const uint8_t *src, size_t width, size_t height, TextureFormat fmt)
		{
			std::vector<uint8_t> out(width * height * 4, 255);
			const size_t bxCount = (width + 3) / 4;
			const size_t byCount = (height + 3) / 4;
			const size_t blockBytes = (fmt == TEXTURE_DXT5) ? 16 : 8;
			uint8_t blockRGBA[4][4][4];
			for (size_t by = 0; by < byCount; ++by) {
				for (size_t bx = 0; bx < bxCount; ++bx) {
					const uint8_t *blk = src + (by * bxCount + bx) * blockBytes;
					if (fmt == TEXTURE_DXT5)
						DecodeDXT5Block(blk, blockRGBA);
					else
						DecodeDXT1Block(blk, blockRGBA);
					for (size_t py = 0; py < 4; ++py) {
						size_t y = by * 4 + py;
						if (y >= height) continue;
						for (size_t px = 0; px < 4; ++px) {
							size_t x = bx * 4 + px;
							if (x >= width) continue;
							uint8_t *dst = &out[(y * width + x) * 4];
							dst[0] = blockRGBA[py][px][0];
							dst[1] = blockRGBA[py][px][1];
							dst[2] = blockRGBA[py][px][2];
							dst[3] = blockRGBA[py][px][3];
						}
					}
				}
			}
			return out;
		}
	} // namespace

	void TextureBuilder::UpdateTextureDecodedDXT(Texture *texture)
	{
		if (m_dds.headerdone_) {
			const size_t w = m_dds.imgdata_.width;
			const size_t h = m_dds.imgdata_.height;
			if (texture->GetDescriptor().type == TEXTURE_2D && m_textureType == TEXTURE_2D) {
				std::vector<uint8_t> rgba = DecodeDXTToRGBA8(
					reinterpret_cast<const uint8_t *>(m_dds.imgdata_.imgData), w, h, m_descriptor.format);
				texture->Update(rgba.data(), vector3f(w, h, 0.0f), TEXTURE_RGBA_8888, 0);
			} else if (texture->GetDescriptor().type == TEXTURE_CUBE_MAP && m_textureType == TEXTURE_CUBE_MAP) {
				size_t faceSize = m_dds.imgdata_.size / m_dds.imgdata_.numImages;
				std::vector<uint8_t> faces[6];
				for (int i = 0; i < 6; ++i) {
					faces[i] = DecodeDXTToRGBA8(
						reinterpret_cast<const uint8_t *>(m_dds.imgdata_.imgData + i * faceSize), w, h, m_descriptor.format);
				}
				TextureCubeData tcd;
				tcd.posX = faces[0].data();
				tcd.negX = faces[1].data();
				tcd.posY = faces[2].data();
				tcd.negY = faces[3].data();
				tcd.posZ = faces[4].data();
				tcd.negZ = faces[5].data();
				texture->Update(tcd, vector3f(w, h, 0.0f), TEXTURE_RGBA_8888, 0);
			}
		} else if (!m_ddsarray.empty()) {
			const TextureDescriptor &desc = texture->GetDescriptor();
			std::vector<std::vector<uint8_t>> decoded(m_layers);
			Texture::vecDataPtr dataPtrs;
			dataPtrs.reserve(m_layers);
			for (size_t i = 0; i < m_layers; ++i) {
				decoded[i] = DecodeDXTToRGBA8(
					reinterpret_cast<const uint8_t *>(m_ddsarray[i].imgdata_.imgData),
					m_ddsarray[i].imgdata_.width,
					m_ddsarray[i].imgdata_.height,
					m_descriptor.format);
				dataPtrs.push_back(decoded[i].data());
			}
			texture->Update(dataPtrs, desc.dataSize, TEXTURE_RGBA_8888, 0);
		}
	}

	Texture *TextureBuilder::GetWhiteTexture(Renderer *r)
	{
		return Model("textures/white.png").GetOrCreateTexture(r, "model");
	}

	Texture *TextureBuilder::GetTransparentTexture(Renderer *r)
	{
		return Model("textures/transparent.png").GetOrCreateTexture(r, "model");
	}

} // namespace Graphics
