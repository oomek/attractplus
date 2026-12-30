/*
 *
 *  Attract-Mode frontend
 *  Copyright (C) 2013 Andrew Mickelson
 *  Copyright (C) 2026 Radek Dutkiewicz
 *
 *  This file is part of Attract-Mode.
 *
 *  Attract-Mode is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  Attract-Mode is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Attract-Mode.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "media.hpp"
#include "zip.hpp"
#include "fe_base.hpp"
#include "fe_file.hpp"
#include "fe_present.hpp"
#include "fe_audio_fx.hpp"
#include "fe_sdl3_gpu.hpp"
#include "fe_time.hpp"
#include "image_loader.hpp"
#include <SDL3/SDL_thread.h>


extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libavutil/opt.h>

}

#include <queue>
#include <array>
#include <deque>
#include <chrono>
#include <limits>
#include <iostream>
#include <thread>
#include <condition_variable>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <memory>
#include <utility>
#include <future>
#include <map>
#include <shared_mutex>
#include <unordered_set>

#if ( LIBAVFORMAT_VERSION_INT >= AV_VERSION_INT( 59, 0, 100 ))
typedef const AVCodec FeAVCodec;
#else
typedef AVCodec FeAVCodec;
#endif

#if ( LIBAVFORMAT_VERSION_INT >= AV_VERSION_INT( 58, 7, 100 ))
  #define FORMAT_CTX_URL m_imp->m_format_ctx->url
#else
  #define FORMAT_CTX_URL m_imp->m_format_ctx->filename
#endif

#define HAVE_CH_LAYOUT ( LIBAVUTIL_VERSION_INT >= AV_VERSION_INT( 57, 28, 100 ))
#define HAVE_DURATION ( LIBAVUTIL_VERSION_INT >= AV_VERSION_INT( 58, 2, 100 ))

#if defined( __aarch64__ ) && defined( __ARM_NEON )
#include <arm_neon.h>

// Native-resolution, 8-bit, limited-range BT.601 to RGBA.
// Use 13-bit fixed-point coefficients, preserving all three full-size planes.
static inline void fe_yuv444_to_rgba_neon( const std::uint8_t *const data[3],
	const int strides[3], std::uint8_t *dst, int width, int height )
{
	constexpr int y_coeff = 9539;
	constexpr int vr_coeff = 13075;
	constexpr int ug_coeff = -3209;
	constexpr int vg_coeff = -6660;
	constexpr int ub_coeff = 16525;
	const int16x8_t y_offset = vdupq_n_s16( 16 );
	const int16x8_t uv_offset = vdupq_n_s16( 128 );
	const uint8x8_t alpha = vdup_n_u8( 255 );
	for ( int row=0; row<height; row++ )
	{
		const std::uint8_t *y = data[0] + static_cast<std::ptrdiff_t>( row ) * strides[0];
		const std::uint8_t *u = data[1] + static_cast<std::ptrdiff_t>( row ) * strides[1];
		const std::uint8_t *v = data[2] + static_cast<std::ptrdiff_t>( row ) * strides[2];
		int x = 0;
		for ( ; x + 8 <= width; x+=8 )
		{
			int16x8_t yy = vsubq_s16( vreinterpretq_s16_u16( vmovl_u8( vld1_u8( y+x ) ) ), y_offset );
			int16x8_t uu = vsubq_s16( vreinterpretq_s16_u16( vmovl_u8( vld1_u8( u+x ) ) ), uv_offset );
			int16x8_t vv = vsubq_s16( vreinterpretq_s16_u16( vmovl_u8( vld1_u8( v+x ) ) ), uv_offset );
			int32x4_t lo = vmull_n_s16( vget_low_s16( yy ), y_coeff );
			int32x4_t hi = vmull_high_n_s16( yy, y_coeff );
			int16x8_t red = vcombine_s16(
				vqrshrn_n_s32( vmlal_n_s16( lo, vget_low_s16( vv ), vr_coeff ), 13 ),
				vqrshrn_n_s32( vmlal_high_n_s16( hi, vv, vr_coeff ), 13 ) );
			int16x8_t green = vcombine_s16(
				vqrshrn_n_s32( vmlal_n_s16( vmlal_n_s16( lo, vget_low_s16( uu ), ug_coeff ), vget_low_s16( vv ), vg_coeff ), 13 ),
				vqrshrn_n_s32( vmlal_high_n_s16( vmlal_high_n_s16( hi, uu, ug_coeff ), vv, vg_coeff ), 13 ) );
			int16x8_t blue = vcombine_s16(
				vqrshrn_n_s32( vmlal_n_s16( lo, vget_low_s16( uu ), ub_coeff ), 13 ),
				vqrshrn_n_s32( vmlal_high_n_s16( hi, uu, ub_coeff ), 13 ) );
			uint8x8x4_t rgba = { vqmovun_s16( red ), vqmovun_s16( green ), vqmovun_s16( blue ), alpha };
			vst4_u8( dst, rgba );
			dst += 32;
		}
		// Handle the final 1-7 pixels without accessing row padding.
		for ( ; x<width; x++ )
		{
			int yy = ( y[x] - 16 ) * y_coeff;
			int uu = u[x] - 128;
			int vv = v[x] - 128;
			dst[0] = std::clamp( ( yy + vr_coeff * vv + 4096 ) >> 13, 0, 255 );
			dst[1] = std::clamp( ( yy + ug_coeff * uu + vg_coeff * vv + 4096 ) >> 13, 0, 255 );
			dst[2] = std::clamp( ( yy + ub_coeff * uu + 4096 ) >> 13, 0, 255 );
			dst[3] = 255;
			dst += 4;
		}
	}
}
#endif

#if defined( __x86_64__ ) && ( defined( __GNUC__ ) || defined( __clang__ ) )
#define FE_YUV444_AVX2
#include <immintrin.h>

// Match the NEON fixed-point conversion without requiring AVX2 for the application.
__attribute__((target("avx2")))
static inline void fe_yuv444_to_rgba_avx2( const std::uint8_t *const data[3],
	const int strides[3], std::uint8_t *dst, int width, int height )
{
	const __m256i y_offset = _mm256_set1_epi16( 16 );
	const __m256i uv_offset = _mm256_set1_epi16( 128 );
	// Signed 16-bit coefficient pairs for the multiply-add instructions.
	const __m256i yv_coeff = _mm256_set1_epi32( ( 13075 << 16 ) | 9539 );
	const __m256i yu_coeff = _mm256_set1_epi32( ( 16525 << 16 ) | 9539 );
	const __m256i uv_coeff = _mm256_set1_epi32( static_cast<int>( ( static_cast<std::uint32_t>( static_cast<std::uint16_t>( -6660 ) ) << 16 ) | static_cast<std::uint16_t>( -3209 ) ) );
	const __m256i y_coeff = _mm256_set1_epi32( 9539 );
	const __m256i rounding = _mm256_set1_epi32( 4096 );
	const __m256i zero = _mm256_setzero_si256();
	const __m256i alpha = _mm256_set1_epi16( 255 );
	for ( int row=0; row<height; row++ )
	{
		const std::uint8_t *y = data[0] + static_cast<std::ptrdiff_t>( row ) * strides[0];
		const std::uint8_t *u = data[1] + static_cast<std::ptrdiff_t>( row ) * strides[1];
		const std::uint8_t *v = data[2] + static_cast<std::ptrdiff_t>( row ) * strides[2];
		int x = 0;
		for ( ; x + 16 <= width; x+=16 )
		{
			__m256i yy = _mm256_sub_epi16( _mm256_cvtepu8_epi16( _mm_loadu_si128( reinterpret_cast<const __m128i *>( y+x ) ) ), y_offset );
			__m256i uu = _mm256_sub_epi16( _mm256_cvtepu8_epi16( _mm_loadu_si128( reinterpret_cast<const __m128i *>( u+x ) ) ), uv_offset );
			__m256i vv = _mm256_sub_epi16( _mm256_cvtepu8_epi16( _mm_loadu_si128( reinterpret_cast<const __m128i *>( v+x ) ) ), uv_offset );
			__m256i red_lo = _mm256_madd_epi16( _mm256_unpacklo_epi16( yy, vv ), yv_coeff );
			__m256i red_hi = _mm256_madd_epi16( _mm256_unpackhi_epi16( yy, vv ), yv_coeff );
			__m256i blue_lo = _mm256_madd_epi16( _mm256_unpacklo_epi16( yy, uu ), yu_coeff );
			__m256i blue_hi = _mm256_madd_epi16( _mm256_unpackhi_epi16( yy, uu ), yu_coeff );
			__m256i green_lo = _mm256_add_epi32( _mm256_madd_epi16( _mm256_unpacklo_epi16( yy, zero ), y_coeff ), _mm256_madd_epi16( _mm256_unpacklo_epi16( uu, vv ), uv_coeff ) );
			__m256i green_hi = _mm256_add_epi32( _mm256_madd_epi16( _mm256_unpackhi_epi16( yy, zero ), y_coeff ), _mm256_madd_epi16( _mm256_unpackhi_epi16( uu, vv ), uv_coeff ) );
			__m256i red = _mm256_packs_epi32( _mm256_srai_epi32( _mm256_add_epi32( red_lo, rounding ), 13 ), _mm256_srai_epi32( _mm256_add_epi32( red_hi, rounding ), 13 ) );
			__m256i green = _mm256_packs_epi32( _mm256_srai_epi32( _mm256_add_epi32( green_lo, rounding ), 13 ), _mm256_srai_epi32( _mm256_add_epi32( green_hi, rounding ), 13 ) );
			__m256i blue = _mm256_packs_epi32( _mm256_srai_epi32( _mm256_add_epi32( blue_lo, rounding ), 13 ), _mm256_srai_epi32( _mm256_add_epi32( blue_hi, rounding ), 13 ) );
			// Saturate to bytes, interleave RGBA and restore sequential pixel order.
			__m256i rg = _mm256_packus_epi16( red, green );
			__m256i ba = _mm256_packus_epi16( blue, alpha );
			rg = _mm256_unpacklo_epi8( rg, _mm256_srli_si256( rg, 8 ) );
			ba = _mm256_unpacklo_epi8( ba, _mm256_srli_si256( ba, 8 ) );
			__m256i rgba_lo = _mm256_unpacklo_epi16( rg, ba );
			__m256i rgba_hi = _mm256_unpackhi_epi16( rg, ba );
			_mm256_storeu_si256( reinterpret_cast<__m256i *>( dst ), _mm256_permute2x128_si256( rgba_lo, rgba_hi, 0x20 ) );
			_mm256_storeu_si256( reinterpret_cast<__m256i *>( dst+32 ), _mm256_permute2x128_si256( rgba_lo, rgba_hi, 0x31 ) );
			dst += 64;
		}
		// Handle the final 1-15 pixels without accessing row padding.
		for ( ; x<width; x++ )
		{
			int yy = ( y[x] - 16 ) * 9539;
			int uu = u[x] - 128;
			int vv = v[x] - 128;
			dst[0] = std::clamp( ( yy + 13075 * vv + 4096 ) >> 13, 0, 255 );
			dst[1] = std::clamp( ( yy - 3209 * uu - 6660 * vv + 4096 ) >> 13, 0, 255 );
			dst[2] = std::clamp( ( yy + 16525 * uu + 4096 ) >> 13, 0, 255 );
			dst[3] = 255;
			dst += 4;
		}
	}
}
#endif

struct FeVideoTransfer::Storage
{
	SDL_GPUTransferBuffer *buffer;
	const std::size_t size;
	bool valid = false;
	std::mutex mutex;
	std::vector<unsigned char> backup;

	Storage( SDL_GPUTransferBuffer *buffer, std::size_t size )
		: buffer( buffer ), size( size ) {}
};

struct FeVideoTransfer::State
{
	std::shared_mutex lifetime;
	std::mutex registry_mutex;
	SDL_GPUDevice *device = nullptr;
	std::unordered_set<std::shared_ptr<Storage>> buffers;
};

FeVideoTransfer::State &FeVideoTransfer::state()
{
	// Resource deleters may run during shutdown of the media worker pool.
	static auto *s = new State;
	return *s;
}

FeVideoTransfer::FeVideoTransfer( std::shared_ptr<Storage> storage )
	: m_storage( std::move( storage ) ) {}

FeVideoTransfer::~FeVideoTransfer()
{
	auto &s = state();
	std::shared_lock<std::shared_mutex> life( s.lifetime );
	std::lock_guard<std::mutex> registry( s.registry_mutex );
	s.buffers.erase( m_storage );
	if ( m_storage->buffer ) SDL_ReleaseGPUTransferBuffer( s.device, m_storage->buffer );
}

void FeVideoTransfer::set_device( SDL_GPUDevice *device )
{
	auto &s = state();
	std::unique_lock<std::shared_mutex> life( s.lifetime );
	if ( device == s.device ) return;
	std::lock_guard<std::mutex> registry( s.registry_mutex );
	for ( const auto &frame : s.buffers )
	{
		if ( !frame->buffer ) continue;
		// Preserve paused/displayed frames across a renderer/device reset.
		// This rare read is performed during device teardown, never per frame.
		if ( frame->valid )
		{
			if ( void *p = SDL_MapGPUTransferBuffer( s.device, frame->buffer, false ) )
			{
				try
				{
					frame->backup.resize( frame->size );
					std::memcpy( frame->backup.data(), p, frame->size );
				}
				catch ( const std::bad_alloc & ) {}
				SDL_UnmapGPUTransferBuffer( s.device, frame->buffer );
			}
		}
		SDL_ReleaseGPUTransferBuffer( s.device, frame->buffer );
		frame->buffer = nullptr;
	}
	s.device = device;
}

std::shared_ptr<FeVideoTransfer> FeVideoTransfer::create( std::size_t size )
{
	auto &s = state();
	std::shared_lock<std::shared_mutex> life( s.lifetime );
	if ( !s.device || !size || size > std::numeric_limits<Uint32>::max() - 64 ) return {};
	SDL_GPUTransferBufferCreateInfo info = {};
	info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	info.size = static_cast<Uint32>( size + 64 );
	auto *buffer = SDL_CreateGPUTransferBuffer( s.device, &info );
	if ( !buffer ) return {};
	auto storage = std::make_shared<Storage>( buffer, size );
	auto frame = std::shared_ptr<FeVideoTransfer>( new FeVideoTransfer( storage ) );
	{
		std::lock_guard<std::mutex> registry( s.registry_mutex );
		s.buffers.insert( storage );
	}
	return frame;
}

std::size_t FeVideoTransfer::size() const
{ return m_storage->size; }

int FeVideoTransfer::write_frame( const void *context, int (*convert)( const void *, unsigned char * ) )
{
	auto &s = state();
	std::shared_lock<std::shared_mutex> life( s.lifetime );
	std::lock_guard<std::mutex> lock( m_storage->mutex );
	if ( !m_storage->buffer ) return -1;
	// SDL cycles storage still referenced by a submitted GPU copy.
	auto *mapped = static_cast<unsigned char *>( SDL_MapGPUTransferBuffer( s.device, m_storage->buffer, true ) );
	if ( !mapped ) return -1;
	const int rows = convert( context, mapped );
	SDL_UnmapGPUTransferBuffer( s.device, m_storage->buffer );
	m_storage->valid = rows > 0;
	return rows;
}

bool FeVideoTransfer::usable( SDL_GPUDevice *device )
{
	auto &s = state();
	std::shared_lock<std::shared_mutex> life( s.lifetime );
	std::lock_guard<std::mutex> lock( m_storage->mutex );
	return s.device == device && m_storage->buffer && m_storage->valid;
}

bool FeVideoTransfer::record_frame( SDL_GPUDevice *device, const void *context,
	bool (*record_copy)( const void *, SDL_GPUTransferBuffer * ) )
{
	auto &s = state();
	std::shared_lock<std::shared_mutex> life( s.lifetime );
	std::lock_guard<std::mutex> lock( m_storage->mutex );
	if ( s.device != device || !m_storage->buffer || !m_storage->valid ) return false;
	return record_copy( context, m_storage->buffer );
}

bool FeVideoTransfer::copy_to( void *pixels, std::size_t size )
{
	if ( !pixels || size < m_storage->size ) return false;
	auto &s = state();
	std::shared_lock<std::shared_mutex> life( s.lifetime );
	std::lock_guard<std::mutex> lock( m_storage->mutex );
	if ( !m_storage->buffer )
	{
		if ( m_storage->backup.size() != m_storage->size ) return false;
		std::memcpy( pixels, m_storage->backup.data(), m_storage->size );
		return true;
	}
	if ( !m_storage->valid ) return false;
	void *mapped = SDL_MapGPUTransferBuffer( s.device, m_storage->buffer, false );
	if ( !mapped ) return false;
	std::memcpy( pixels, mapped, m_storage->size );
	SDL_UnmapGPUTransferBuffer( s.device, m_storage->buffer );
	return true;
}

std::shared_ptr<const unsigned char> FeVideoTransfer::snapshot()
{
	auto pixels = std::shared_ptr<unsigned char>( new unsigned char[m_storage->size], std::default_delete<unsigned char[]>() );
	if ( !copy_to( pixels.get(), m_storage->size ) ) return {};
	return pixels;
}

int fe_media_interrupt( void *opaque );

namespace
{
	std::atomic<unsigned long long> media_ids{ 0 };
	constexpr int FE_MEDIA_AUDIO_QUEUE_TARGET_FRAMES = 4800;
	constexpr int FE_MEDIA_AUDIO_QUEUE_LOW_FRAMES = 2400;
	constexpr int FE_MEDIA_AUDIO_PROCESS_CHUNK_FRAMES = 480;

	// Producers keep independent I/O and deadlines, but simultaneous codec work
	// is bounded by CPU capacity. Audio refills take priority over video work.
	class FeMediaDecodeLock
	{
		static std::mutex mutex;
		static std::deque<std::condition_variable *> audio_ready;
		static std::deque<std::condition_variable *> video_ready;
		static unsigned int available;
		bool m_acquired;
		static void notify_ready()
		{
			auto &ready = audio_ready.empty() ? video_ready : audio_ready;
			if ( available > 0 && !ready.empty() )
				ready.front()->notify_one();
		}

	public:
		FeMediaDecodeLock( const FeMediaDecodeLock & ) = delete;
		FeMediaDecodeLock &operator=( const FeMediaDecodeLock & ) = delete;

		FeMediaDecodeLock( const std::atomic<bool> &stop, bool audio, std::condition_variable &wake )
			: m_acquired( false )
		{
			std::unique_lock<std::mutex> lock( mutex );
			auto &ready = audio ? audio_ready : video_ready;
			if ( !stop && ( available == 0 || !audio_ready.empty() || ( !audio && !video_ready.empty() ) ) )
			{
				ready.push_back( &wake );
				while ( !stop && ( available == 0 || ready.front() != &wake || ( !audio && !audio_ready.empty() ) ) )
					wake.wait( lock );
				ready.erase( std::find( ready.begin(), ready.end(), &wake ) );
			}
			if ( !stop )
			{
				--available;
				m_acquired = true;
			}
			notify_ready();
		}

		~FeMediaDecodeLock()
		{
			if ( m_acquired )
			{
				std::lock_guard<std::mutex> lock( mutex );
				++available;
				notify_ready();
			}
		}

		bool acquired() const { return m_acquired; }
		static void notify_stop( std::condition_variable &wake )
		{
			std::lock_guard<std::mutex> lock( mutex );
			wake.notify_one();
		}
	};

	std::mutex FeMediaDecodeLock::mutex;
	std::deque<std::condition_variable *> FeMediaDecodeLock::audio_ready;
	std::deque<std::condition_variable *> FeMediaDecodeLock::video_ready;
	unsigned int FeMediaDecodeLock::available = std::max( 1u, std::thread::hardware_concurrency() );

	std::atomic<unsigned int> active_media_count( 0 );

	// Keep producer threads across files instead of repeating native thread
	// startup and teardown while the frontend is rendering a new selection.
	class FeMediaWorkerPool
	{
		std::mutex m_mutex;
		std::condition_variable m_wake;
		std::queue<std::packaged_task<void()>> m_jobs;
		std::vector<std::thread> m_threads;
		unsigned int m_limit;
		unsigned int m_idle = 0;
		bool m_stop = false;

		void run()
		{
			if ( !SDL_SetCurrentThreadPriority( SDL_THREAD_PRIORITY_LOW ) )
				FeDebug() << "Unable to lower media loading priority: " << SDL_GetError() << std::endl;
			for ( ;; )
			{
				std::unique_lock<std::mutex> lock( m_mutex );
				m_wake.wait( lock, [this] { return m_stop || !m_jobs.empty(); } );
				if ( m_jobs.empty() )
					return;
				auto job = std::move( m_jobs.front() );
				m_jobs.pop();
				--m_idle;
				lock.unlock();
				job();
				lock.lock();
				++m_idle;
			}
		}

	public:
		FeMediaWorkerPool( unsigned int limit ) : m_limit( limit ) {}

		~FeMediaWorkerPool()
		{
			{
				std::lock_guard<std::mutex> lock( m_mutex );
				m_stop = true;
			}
			m_wake.notify_all();
			for ( auto &thread : m_threads )
				thread.join();
		}

		std::future<void> submit( std::packaged_task<void()> job )
		{
			auto result = job.get_future();
			{
				std::lock_guard<std::mutex> lock( m_mutex );
				m_jobs.push( std::move( job ) );
				const unsigned int limit = m_limit ? m_limit : std::max( 1u, active_media_count.load() );
				if ( m_idle < m_jobs.size() && m_threads.size() < limit )
				{
					++m_idle;
					m_threads.emplace_back( &FeMediaWorkerPool::run, this );
				}
			}
			m_wake.notify_one();
			return result;
		}

		static std::shared_ptr<FeMediaWorkerPool> producers()
		{
			static auto pool = std::make_shared<FeMediaWorkerPool>( 0 );
			return pool;
		}
	};

	bool fe_is_attached_picture_stream( const AVStream *stream )
	{
		if ( !stream )
			return false;

		if ( stream->disposition & AV_DISPOSITION_ATTACHED_PIC )
			return true;

		return stream->attached_pic.size > 0;
	}
}

//
// As of Nov, 2017 RetroPie's default version of avcodec is old enough
// that it doesn't define AV_INPUT_PADDING_SIZE
//
#ifndef AV_INPUT_BUFFER_PADDING_SIZE
#define AV_INPUT_BUFFER_PADDING_SIZE FF_INPUT_BUFFER_PADDING_SIZE
#endif

void print_ffmpeg_version_info()
{
	FeLog() << "avcodec " << LIBAVCODEC_VERSION_MAJOR
		<< '.' << LIBAVCODEC_VERSION_MINOR
		<< '.' << LIBAVCODEC_VERSION_MICRO

		<< " / avformat " << LIBAVFORMAT_VERSION_MAJOR
		<< '.' << LIBAVFORMAT_VERSION_MINOR
		<< '.' << LIBAVFORMAT_VERSION_MICRO

		<< " / swscale " << LIBSWSCALE_VERSION_MAJOR
		<< '.' << LIBSWSCALE_VERSION_MINOR
		<< '.' << LIBSWSCALE_VERSION_MICRO

		<< " / avutil " << LIBAVUTIL_VERSION_MAJOR
		<< '.' << LIBAVUTIL_VERSION_MINOR
		<< '.' << LIBAVUTIL_VERSION_MICRO

		<< " / swresample " << LIBSWRESAMPLE_VERSION_MAJOR
		<< '.' << LIBSWRESAMPLE_VERSION_MINOR
		<< '.' << LIBSWRESAMPLE_VERSION_MICRO

		<< std::endl;
}

//
// One producer owns the demuxer and both codecs. Only completed video frames
// and playback controls cross the frontend/producer boundary.
//
class FeMediaImp
{
public:
	FeMediaImp( FeMedia::Type t );
	void close();

	FeMedia::Type m_type;
	AVFormatContext *m_format_ctx;
	AVIOContext *m_io_ctx;
	bool m_read_eof;
	bool m_rewind;
	bool m_restart;
	bool m_multiframe;
	FeTime m_duration;
	FeClock m_timer;
	std::future<void> m_producer_task;
	std::future<void> m_open_task;
	std::shared_ptr<FeMediaWorkerPool> m_producers = FeMediaWorkerPool::producers();
	std::atomic<bool> m_counted{false};
	std::mutex m_mutex;
	std::condition_variable m_wake;
	std::atomic<bool> m_stop;
	std::atomic<bool> m_close_input;
	std::atomic<bool> m_playing;
	std::atomic<std::int64_t> m_time;
	std::atomic<std::int64_t> m_audio_clock_offset;
	std::atomic<std::int64_t> m_audio_clock_end;
	std::uint64_t m_audio_frames;
	double m_refresh_rate;
	std::atomic<int> m_open_result;
	bool m_open_async;
	bool m_new_effects = false;
	bool m_normalise = true;
	float m_media_volume = 1.0f;
};

class FeBaseStream
{
private:
	std::queue<AVPacket *> m_packetq;
	std::size_t m_packet_bytes;

public:
	bool at_end;
	bool draining;
	bool needs_packet;
	AVCodecContext *codec_ctx;
	FeAVCodec *codec;
	int stream_id;
	AVFrame *frame;

	FeBaseStream();
	virtual ~FeBaseStream();
	void stop();
	void push_packet( AVPacket *pkt );
	bool has_packet_room() const;
	int decode_frame( bool eof );
};

class FeAudioImp : public FeBaseStream
{
public:
	SwrContext *resample_ctx;
	std::vector<float> decoded_samples;
	std::vector<float> processed_samples;

	FeAudioImp();
	~FeAudioImp();

	bool process_frame( AVFrame *frame, std::vector<float> &samples );
};

class FeVideoImp : public FeBaseStream
{
	friend class FeMedia;

private:
	struct Frame
	{
		std::shared_ptr<std::uint8_t> pixels;
		std::shared_ptr<FeVideoTransfer> transfer;
		FeTime time;
		bool opaque = false;
	};

	FeMedia *m_parent;
	std::array<Frame, 4> m_frames;
	std::deque<int> m_ready_frames;
	std::deque<int> m_free_frames;
	int m_displayed_frame;
	std::mutex m_image_mutex;
	FeTime refresh_interval;
	FeTime half_frame_offset;
	FeTime presentation_time;
	FeTime previous_time;
	AVRational time_base;
	int64_t start_time;
	FeTime frame_duration;
	FeTime next_frame_time;
	SwsContext *sws_ctx;
	int source_width = 0;
	int source_height = 0;
	AVPixelFormat source_format = AV_PIX_FMT_NONE;

public:
	int disptex_width;
	int disptex_height;
	std::atomic<unsigned long long> frame_serial;

	FeVideoImp( FeMedia *parent );
	~FeVideoImp();

	void stop();
	void init_rgba_buffer();
	bool get_rgba_frame_dimensions( unsigned int &width, unsigned int &height );
	bool copy_rgba_frame( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height );
	bool copy_rgba_frame_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height );
	void clear_rgba_frame();
	bool tick();
	bool queue_frame();
	bool has_frame_room();
	bool frames_pending();
	FeTime next_frame_delay();
};

FeMediaImp::FeMediaImp( FeMedia::Type t )
	: m_type( t ),
	m_format_ctx( NULL ),
	m_io_ctx( NULL ),
	m_read_eof( false ),
	m_rewind( false ),
	m_restart( false ),
	m_multiframe( false ),
	m_stop( true ),
	m_close_input( false ),
	m_playing( false ),
	m_time( 0 ),
	m_audio_clock_offset( 0 ),
	m_audio_clock_end( 0 ),
	m_audio_frames( 0 ),
	m_refresh_rate( 0.0 ),
	m_open_result( 0 ),
	m_open_async( false )
{
	m_timer.reset();
}

void FeMediaImp::close()
{
	if ( m_format_ctx )
		avformat_close_input( &m_format_ctx );

	if ( m_io_ctx )
	{
		delete static_cast<FeInputStream *>( m_io_ctx->opaque );
		av_free( m_io_ctx->buffer );
		av_free( m_io_ctx );
		m_io_ctx = NULL;
	}

	m_read_eof = false;
}

FeBaseStream::FeBaseStream()
	: m_packet_bytes( 0 ),
	at_end( false ),
	draining( false ),
	needs_packet( true ),
	codec_ctx( NULL ),
	codec( NULL ),
	stream_id( -1 ),
	frame( av_frame_alloc() )
{
}

FeBaseStream::~FeBaseStream()
{
	stop();
	av_frame_free( &frame );
	avcodec_free_context( &codec_ctx );
}

void FeBaseStream::stop()
{
	while ( !m_packetq.empty() )
	{
		AVPacket *packet = m_packetq.front();
		m_packetq.pop();
		av_packet_free( &packet );
	}
	m_packet_bytes = 0;
	at_end = false;
	draining = false;
	needs_packet = true;
	if ( frame )
		av_frame_unref( frame );
}

void FeBaseStream::push_packet( AVPacket *pkt )
{
	m_packet_bytes += pkt->size;
	m_packetq.push( pkt );
	needs_packet = false;
}

bool FeBaseStream::has_packet_room() const
{
	return m_packetq.size() < 64 && m_packet_bytes < 4 * 1024 * 1024;
}

int FeBaseStream::decode_frame( bool eof )
{
	av_frame_unref( frame );
	for (;;)
	{
		int result = avcodec_receive_frame( codec_ctx, frame );
		if ( result != AVERROR( EAGAIN ) )
		{
			needs_packet = false;
			if ( result == AVERROR_EOF )
				at_end = true;
			return result;
		}

		if ( m_packetq.empty() && !eof )
		{
			needs_packet = true;
			return result;
		}
		if ( draining )
			return AVERROR_INVALIDDATA;

		AVPacket *packet = m_packetq.empty() ? NULL : m_packetq.front();
		result = avcodec_send_packet( codec_ctx, packet );
		// A receive and send cannot both return EAGAIN. Keep unaccepted input.
		if ( result == AVERROR( EAGAIN ) )
			return AVERROR_INVALIDDATA;
		if ( result < 0 )
			return result;

		if ( packet )
		{
			m_packet_bytes -= packet->size;
			m_packetq.pop();
			av_packet_free( &packet );
		}
		else
			draining = true;
	}
}

FeAudioImp::FeAudioImp()
	: FeBaseStream(),
	resample_ctx( NULL )
{
}

FeAudioImp::~FeAudioImp()
{
	if ( resample_ctx )
	{
		swr_free( &resample_ctx );
		resample_ctx = NULL;
	}
}

bool FeAudioImp::process_frame( AVFrame *frame, std::vector<float> &samples )
{
	if ( !resample_ctx )
	{
		if ( !frame )
			return true;
		resample_ctx = swr_alloc();
		if ( !resample_ctx )
		{
			FeLog() << "Error allocating audio format converter." << std::endl;
			return false;
		}

#if HAVE_CH_LAYOUT
		AVChannelLayout layout = AV_CHANNEL_LAYOUT_MASK( 0, 0 );
		av_channel_layout_copy( &layout, &codec_ctx->ch_layout );
		if ( !av_channel_layout_check( &layout ) )
			av_channel_layout_default( &layout, codec_ctx->ch_layout.nb_channels );

		AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
		av_opt_set_chlayout( resample_ctx, "in_chlayout", &layout, 0 );
		av_opt_set_chlayout( resample_ctx, "out_chlayout", &out_layout, 0 );
		av_channel_layout_uninit( &layout );
#else
		int64_t channel_layout = codec_ctx->channel_layout;
		if ( !channel_layout )
			channel_layout = av_get_default_channel_layout( codec_ctx->channels );
		av_opt_set_int( resample_ctx, "in_channel_layout", channel_layout, 0 );
		av_opt_set_int( resample_ctx, "out_channel_layout", AV_CH_LAYOUT_STEREO, 0 );
#endif

		av_opt_set_int( resample_ctx, "in_sample_fmt", codec_ctx->sample_fmt, 0 );
		av_opt_set_int( resample_ctx, "in_sample_rate", codec_ctx->sample_rate, 0 );
		av_opt_set_int( resample_ctx, "out_sample_fmt", AV_SAMPLE_FMT_FLT, 0 );
		av_opt_set_int( resample_ctx, "out_sample_rate", FeSdlAudioBackend::get().sample_rate(), 0 );

		if ( swr_init( resample_ctx ) < 0 )
		{
			FeLog() << "Error initializing media audio converter." << std::endl;
			swr_free( &resample_ctx );
			return false;
		}
	}

	const int in_sample_rate = frame && frame->sample_rate > 0 ? frame->sample_rate : codec_ctx->sample_rate;
	const int max_out_samples = av_rescale_rnd(
		swr_get_delay( resample_ctx, in_sample_rate ) + ( frame ? frame->nb_samples : 0 ),
		FeSdlAudioBackend::get().sample_rate(),
		in_sample_rate,
		AV_ROUND_UP );
	if ( max_out_samples <= 0 )
		return true;

	std::vector<float> converted_samples( static_cast<std::size_t>( max_out_samples ) * FeSdlAudioBackend::get().channel_count() );
	uint8_t *output_data[1] =
	{
		reinterpret_cast<uint8_t *>( converted_samples.data() )
	};

	const int out_samples = swr_convert(
		resample_ctx,
		output_data,
		max_out_samples,
		frame ? const_cast<const uint8_t **>( frame->extended_data ) : NULL,
		frame ? frame->nb_samples : 0 );

	if ( out_samples < 0 )
	{
		FeLog() << "Error performing media audio conversion." << std::endl;
		return false;
	}

	converted_samples.resize( static_cast<std::size_t>( out_samples ) * FeSdlAudioBackend::get().channel_count() );
	samples.insert( samples.end(), converted_samples.begin(), converted_samples.end() );
	return true;
}


FeVideoImp::FeVideoImp( FeMedia *parent )
	: m_parent( parent ),
	m_displayed_frame( -1 ),
	start_time( 0 ),
	frame_duration( fe_seconds( 1.0 / 30.0 ) ),
	sws_ctx( NULL ),
	disptex_width( 0 ),
	disptex_height( 0 ),
	frame_serial( 0 )
{
	const double refresh_rate = parent->m_imp->m_refresh_rate;
	if ( refresh_rate > 0.0 )
	{
		refresh_interval = fe_seconds( 1.0 / refresh_rate );
		half_frame_offset = fe_seconds( 0.5 / refresh_rate );
	}
}

FeVideoImp::~FeVideoImp()
{
	stop();
}

void FeVideoImp::stop()
{
	FeBaseStream::stop();
	std::lock_guard<std::mutex> lock( m_image_mutex );
	m_ready_frames.clear();
	m_free_frames.clear();
	for ( int i = 0; i < static_cast<int>( m_frames.size() ); ++i )
		if ( i != m_displayed_frame )
			m_free_frames.push_back( i );
	next_frame_time = FeTime();
	if ( sws_ctx )
	{
		sws_freeContext( sws_ctx );
		sws_ctx = NULL;
	}
}

void FeVideoImp::init_rgba_buffer()
{
	stop();
	frame_serial.store( 0, std::memory_order_release );
}

bool FeVideoImp::get_rgba_frame_dimensions( unsigned int &width, unsigned int &height )
{
	if ( disptex_width <= 0 || disptex_height <= 0 )
		return false;
	width = static_cast<unsigned int>( disptex_width );
	height = static_cast<unsigned int>( disptex_height );
	return true;
}

bool FeVideoImp::copy_rgba_frame( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height )
{
	// The frontend pins this buffer until its next tick. The producer only
	// writes free buffers, so a display copy never needs its queue lock.
	if ( m_displayed_frame < 0 || !get_rgba_frame_dimensions( width, height ) )
		return false;
	const Frame &frame = m_frames[m_displayed_frame];
	if ( frame.transfer )
	{
		pixels.resize( static_cast<std::size_t>( width ) * height * 4 );
		return frame.transfer->copy_to( pixels.data(), pixels.size() );
	}
	const std::uint8_t *source = frame.pixels.get();
	if ( !source ) return false;
	pixels.assign( source, source + static_cast<std::size_t>( width ) * height * 4 );
	return true;
}

bool FeVideoImp::copy_rgba_frame_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height )
{
	if ( !pixels || m_displayed_frame < 0 || !get_rgba_frame_dimensions( width, height ) )
		return false;
	const std::size_t size = static_cast<std::size_t>( width ) * height * 4;
	if ( pixel_count < size )
		return false;
	const Frame &frame = m_frames[m_displayed_frame];
	if ( frame.transfer ) return frame.transfer->copy_to( pixels, pixel_count );
	if ( !frame.pixels ) return false;
	std::memcpy( pixels, frame.pixels.get(), size );
	return true;
}

void FeVideoImp::clear_rgba_frame()
{
	std::lock_guard<std::mutex> lock( m_image_mutex );
	if ( m_displayed_frame >= 0 )
		m_free_frames.push_back( m_displayed_frame );
	m_displayed_frame = -1;
	while ( !m_ready_frames.empty() )
	{
		m_free_frames.push_back( m_ready_frames.front() );
		m_ready_frames.pop_front();
	}
	frame_serial.store( 0, std::memory_order_release );
}

bool FeVideoImp::tick()
{
	const FeTime time = m_parent->get_video_time() + half_frame_offset;
	const FeTime next = presentation_time + refresh_interval;
	// Vsync paces presentation, but CPU wakeups can straddle a frame deadline.
	// Keep a regular refresh cadence while it remains within one refresh of
	// the media clock, including when queued GPU frames cause CPU ticks to
	// arrive in bursts. Stalls, restarts and a stopped clock reanchor.
	FeTime now = time;
	if ( previous_time > half_frame_offset && time > previous_time && refresh_interval > FeTime() &&
		std::abs( ( next - time ).asMicroseconds() ) < refresh_interval.asMicroseconds() )
		now = next;
	previous_time = time;
	presentation_time = now;
	bool changed = false;
	{
		std::unique_lock<std::mutex> lock( m_image_mutex, std::try_to_lock );
		if ( !lock.owns_lock() )
			return false;
		while ( !m_ready_frames.empty() && m_frames[m_ready_frames.front()].time <= now )
		{
			if ( m_displayed_frame >= 0 )
				m_free_frames.push_back( m_displayed_frame );
			m_displayed_frame = m_ready_frames.front();
			m_ready_frames.pop_front();
			changed = true;
		}
		if ( changed )
			frame_serial.fetch_add( 1, std::memory_order_release );
	}
	if ( changed )
		m_parent->m_imp->m_wake.notify_one();
	return changed;
}

bool FeVideoImp::has_frame_room()
{
	const FeTime now = m_parent->get_video_time() - half_frame_offset;
	std::lock_guard<std::mutex> lock( m_image_mutex );
	// Keep a refresh of history for the frontend's presentation phase, even
	// when its CPU wakeup comes after the next media deadline.
	while ( m_ready_frames.size() > 1 && m_frames[m_ready_frames[1]].time <= now )
	{
		m_free_frames.push_back( m_ready_frames.front() );
		m_ready_frames.pop_front();
	}
	return m_ready_frames.size() < 3 && !m_free_frames.empty();
}

bool FeVideoImp::frames_pending()
{
	std::lock_guard<std::mutex> lock( m_image_mutex );
	return !m_ready_frames.empty();
}

FeTime FeVideoImp::next_frame_delay()
{
	const FeTime now = m_parent->get_video_time() + half_frame_offset;
	std::lock_guard<std::mutex> lock( m_image_mutex );
	for ( int index : m_ready_frames )
		if ( m_frames[index].time > now )
			return m_frames[index].time - now;
	return fe_milliseconds( 20 );
}

bool FeVideoImp::queue_frame()
{
	int64_t pts = frame->best_effort_timestamp;
	FeTime frame_time = ( pts == AV_NOPTS_VALUE )
		? next_frame_time
		: fe_seconds( ( pts - start_time ) * av_q2d( time_base ) );
#if HAVE_DURATION
	const int64_t duration = frame->duration;
#else
	const int64_t duration = frame->pkt_duration;
#endif
	const FeTime span = duration > 0 ? fe_seconds( duration * av_q2d( time_base ) ) : frame_duration;
	// Some containers round constant-rate timestamps to whole milliseconds.
	// Keep their nominal cadence without flattening variable frame durations
	// or larger timestamp discontinuities.
	const bool regular_span = std::abs( ( span - frame_duration ).asMicroseconds() ) <= 1000;
	if ( regular_span && std::abs( ( frame_time - next_frame_time ).asMicroseconds() ) <= 1000 )
		frame_time = next_frame_time;
	next_frame_time = frame_time + ( regular_span ? frame_duration : span );

	// Catch up without spending conversion/upload work on expired frames.
	if ( next_frame_time < m_parent->get_video_time() - half_frame_offset && frame_serial.load( std::memory_order_acquire ) != 0 )
		return true;

	bool use_simd = false;
#if ( defined( __aarch64__ ) && defined( __ARM_NEON ) ) || defined( FE_YUV444_AVX2 )
	// Keep the existing converter for scaling, other pixel formats and colour spaces.
	use_simd = frame->format == AV_PIX_FMT_YUV444P &&
		frame->width == disptex_width && frame->height == disptex_height &&
		( frame->color_range == AVCOL_RANGE_UNSPECIFIED || frame->color_range == AVCOL_RANGE_MPEG ) &&
		( frame->colorspace == AVCOL_SPC_UNSPECIFIED || frame->colorspace == AVCOL_SPC_SMPTE170M || frame->colorspace == AVCOL_SPC_BT470BG );
#if defined( FE_YUV444_AVX2 )
	use_simd = use_simd && SDL_HasAVX2();
#endif
#endif
	if ( !use_simd && ( !sws_ctx || source_width != frame->width || source_height != frame->height || source_format != frame->format ) )
	{
		int sws_flags = SWS_BILINEAR;
		if ( ( frame->width & 0x7 ) || ( frame->height & 0x7 ) )
			sws_flags |= SWS_ACCURATE_RND;
		sws_ctx = sws_getCachedContext( sws_ctx,
			frame->width, frame->height, static_cast<AVPixelFormat>( frame->format ),
			disptex_width, disptex_height, AV_PIX_FMT_RGBA, sws_flags, NULL, NULL, NULL );
		source_width = frame->width;
		source_height = frame->height;
		source_format = static_cast<AVPixelFormat>( frame->format );
	}
	if ( !use_simd && !sws_ctx )
	{
		FeLog() << "Error allocating video colour converter." << std::endl;
		return false;
	}

	int index;
	{
		std::lock_guard<std::mutex> lock( m_image_mutex );
		index = m_free_frames.front();
		m_free_frames.pop_front();
	}
	Frame &output = m_frames[index];
	const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get( static_cast<AVPixelFormat>( frame->format ) );
	output.opaque = descriptor && !( descriptor->flags & ( AV_PIX_FMT_FLAG_ALPHA | AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_HWACCEL ) );
	const std::size_t size = static_cast<std::size_t>( disptex_width ) * disptex_height * 4;
	const auto convert = [&]( std::uint8_t *destination )
	{
		std::uint8_t *buffers[4] = { destination, NULL, NULL, NULL };
		int linesize[4] = { disptex_width * 4, 0, 0, 0 };
		int rows;
#if ( defined( __aarch64__ ) && defined( __ARM_NEON ) ) || defined( FE_YUV444_AVX2 )
		if ( use_simd )
		{
			const std::uint8_t *planes[3] = { frame->data[0], frame->data[1], frame->data[2] };
#if defined( FE_YUV444_AVX2 )
			fe_yuv444_to_rgba_avx2( planes, frame->linesize, buffers[0], disptex_width, disptex_height );
#else
			fe_yuv444_to_rgba_neon( planes, frame->linesize, buffers[0], disptex_width, disptex_height );
#endif
			rows = disptex_height;
		}
		else
#endif
			rows = sws_scale( sws_ctx, frame->data, frame->linesize, 0, frame->height, buffers, linesize );
		return rows;
	};
	int rows = -1;
	if ( !output.transfer || output.transfer.use_count() != 1 || output.transfer->size() != size )
		output.transfer = FeVideoTransfer::create( size );
	if ( output.transfer )
		rows = output.transfer->write( convert );
	if ( rows == disptex_height )
		output.pixels.reset();
	else
	{
		output.transfer.reset();
		if ( !output.pixels || output.pixels.use_count() != 1 )
			output.pixels.reset( static_cast<std::uint8_t *>( av_malloc( size ) ), av_free );
		if ( output.pixels )
			rows = convert( output.pixels.get() );
	}
	{
		std::lock_guard<std::mutex> lock( m_image_mutex );
		if ( rows != disptex_height )
		{
			m_free_frames.push_back( index );
			FeLog() << "Error converting video frame." << std::endl;
			return false;
		}
		output.time = frame_time;
		m_ready_frames.push_back( index );
	}
	return true;
}

FeMedia::FeMedia( Type t, std::shared_ptr<FeAudioEffectsManager> effects_manager )
	: m_id( ++media_ids ),
	m_audio( NULL ),
	m_video( NULL ),
	m_audio_effects( std::move( effects_manager ) ),
	m_sample_filter( nullptr ),
	m_aspect_ratio( 1.0f ),
	m_volume( 100.0f ),
	m_pan( 0.0f ),
	m_audio_pending_offset( 0 )
{
	m_imp = new FeMediaImp( t );
	FePresent *fep = FePresent::script_get_fep();
	if ( fep )
	{
		m_imp->m_refresh_rate = std::max( 1.0, fep->get_refresh_rate() );
		m_imp->m_normalise = fep->get_fes()->get_loudness();
		m_imp->m_media_volume = fep->get_fes()->get_play_volume( FeSoundInfo::Movie ) / 100.0f;
		auto* normaliser = m_audio_effects->get_effect<FeAudioNormaliser>();
		if ( normaliser )
			normaliser->set_enabled( fep->get_fes()->get_loudness() );
	}
}

FeMedia::~FeMedia()
{
	close();
	delete m_imp;
}

bool FeMedia::ensure_audio_stream()
{
	if ( !m_audio || !m_audio_stream.ensure_open() )
		return false;
	std::ignore = m_audio_stream.set_gain( m_volume.load( std::memory_order_relaxed ) / 100.0f );
	return true;
}

void FeMedia::clear_pending_audio()
{
	m_audio_pending_samples.clear();
	m_audio_pending_offset = 0;
}

void FeMedia::append_pending_audio( const std::vector<float> &samples )
{
	if ( m_audio_pending_offset >= m_audio_pending_samples.size() )
		clear_pending_audio();
	m_audio_pending_samples.insert( m_audio_pending_samples.end(), samples.begin(), samples.end() );
}

bool FeMedia::queue_pending_audio( std::vector<float> &processed_samples )
{
	const int channel_count = FeSdlAudioBackend::get().channel_count();
	while ( m_audio_pending_offset < m_audio_pending_samples.size() && !m_imp->m_stop )
	{
		const int queue_headroom = FE_MEDIA_AUDIO_QUEUE_TARGET_FRAMES - m_audio_stream.queued_frames();
		if ( queue_headroom <= 0 )
			break;
		const std::size_t remaining_frames = ( m_audio_pending_samples.size() - m_audio_pending_offset ) / channel_count;
		const unsigned int frame_count = static_cast<unsigned int>( std::min<std::size_t>(
			remaining_frames, std::min( FE_MEDIA_AUDIO_PROCESS_CHUNK_FRAMES, queue_headroom ) ) );
		if ( frame_count == 0 )
			break;

		processed_samples.resize( static_cast<std::size_t>( frame_count ) * channel_count );
		m_audio_effects->process_all( m_audio_pending_samples.data() + m_audio_pending_offset,
			processed_samples.data(), frame_count, channel_count );
		fe_audio_apply_balance( processed_samples, m_pan.load( std::memory_order_relaxed ), false, Vec3f() );
		if ( !m_audio_stream.queue_frames( processed_samples.data(), frame_count ) )
			return false;
		m_imp->m_audio_frames += frame_count;
		m_audio_pending_offset += static_cast<std::size_t>( frame_count ) * channel_count;
	}
	if ( m_audio_pending_offset >= m_audio_pending_samples.size() )
		clear_pending_audio();
	return true;
}

FeTime FeMedia::get_video_time()
{
	FeTime time = m_imp->m_timer.isRunning() ? m_imp->m_duration : FeTime();
	if ( m_imp->m_playing || m_imp->m_stop )
	{
		time = m_imp->m_timer.getElapsedTime();
		const std::int64_t audio_end = m_imp->m_audio_clock_end.load( std::memory_order_acquire );
		if ( audio_end == 0 )
			time = FeTime(); // Wait for the first PCM before advancing audio/video time.
		else
		{
			time += fe_microseconds( m_imp->m_audio_clock_offset.load( std::memory_order_relaxed ) );
			if ( audio_end > 0 )
				time = std::min( time, fe_microseconds( audio_end ) );
		}
	}
	// SDL consumes input in device-sized blocks. Updating its clock estimate
	// must not move script time or presentation deadlines backwards.
	const std::int64_t current = std::max<std::int64_t>( 0, time.asMicroseconds() );
	std::int64_t previous = m_imp->m_time.load( std::memory_order_relaxed );
	while ( previous < current && !m_imp->m_time.compare_exchange_weak( previous, current, std::memory_order_relaxed ) )
	{
	}
	return fe_microseconds( std::max( previous, current ) );
}

void FeMedia::play()
{
	std::unique_lock<std::mutex> lock( m_imp->m_mutex );
	if ( m_imp->m_playing || ( !m_video && !m_audio ) )
		return;
	if ( m_imp->m_producer_task.valid() && m_imp->m_stop )
	{
		lock.unlock();
		stop();
		lock.lock();
	}

	// The producer opens audio before queuing PCM. Keep its clock at zero
	// until then, without waiting for the audio device on the frontend.
	const bool restart = m_imp->m_producer_task.valid();
	if ( !m_imp->m_counted.exchange( true ) )
		++active_media_count;
	m_imp->m_time = 0;
	m_imp->m_audio_clock_offset = 0;
	m_imp->m_audio_clock_end = m_audio && ( restart || !m_audio->at_end ) ? 0 : -1;
	m_imp->m_timer.restart();
	m_imp->m_stop = false;
	m_imp->m_playing = true;
	if ( restart )
	{
		// At EOF the producer waits under this mutex. It can rewind without
		// joining a thread or rebuilding an SDL stream on the frontend.
		m_imp->m_restart = true;
		m_imp->m_wake.notify_one();
	}
	else
	{
		m_imp->m_restart = false;
		m_imp->m_audio_frames = 0;
		m_imp->m_producer_task = m_imp->m_producers->submit( std::packaged_task<void()>(
			std::bind( &FeMedia::media_thread, this ) ) );
	}
}

void FeMedia::signal_stop( bool close_input )
{
	{
		std::lock_guard<std::mutex> lock( m_imp->m_mutex );
		if ( close_input )
		{
			m_imp->m_close_input = true;
		}
		if ( m_imp->m_counted.exchange( false ) )
			--active_media_count;
		m_imp->m_stop = true;
	}
	m_imp->m_wake.notify_one();
	FeMediaDecodeLock::notify_stop( m_imp->m_wake );
}

void FeMedia::stop()
{
	signal_stop();
	if ( m_imp->m_open_task.valid() )
		m_imp->m_open_task.get();
	if ( m_imp->m_producer_task.valid() )
	{
		m_imp->m_producer_task.get();
		m_imp->m_rewind = true;
	}
	m_imp->m_timer.stop();
	m_imp->m_playing = false;
	m_audio_stream.clear();
	m_audio_stream.destroy();
	reset_decoder();
}

void FeMedia::reset_decoder()
{
	clear_pending_audio();
	m_imp->m_audio_frames = 0;

	if ( m_audio )
	{
		m_audio->stop();
		avcodec_flush_buffers( m_audio->codec_ctx );
		swr_free( &m_audio->resample_ctx );
	}
	if ( m_video )
	{
		m_video->stop();
		avcodec_flush_buffers( m_video->codec_ctx );
	}
	m_audio_effects->reset_all();
	m_imp->m_read_eof = false;
}

void FeMedia::close()
{
	stop();
	m_sample_filter = nullptr;
	// Close files before freeing decoder buffers, which can be expensive.
	m_imp->close();
	delete m_audio;
	m_audio = NULL;
	delete m_video;
	m_video = NULL;
	m_imp->m_open_async = false;
}

bool FeMedia::is_playing()
{
	return !m_imp->m_stop && m_imp->m_playing;
}

float FeMedia::getVolume() const
{
	return m_volume.load( std::memory_order_relaxed );
}

void FeMedia::setVolume( float volume )
{
	m_volume.store( volume, std::memory_order_relaxed );
	m_imp->m_wake.notify_one();
	auto* normaliser = m_audio_effects->get_effect<FeAudioNormaliser>();
	if ( normaliser )
		normaliser->set_media_volume( volume / 100.0f );
}

float FeMedia::getPan() const
{
	return m_pan.load( std::memory_order_relaxed );
}

void FeMedia::setPan( float pan )
{
	m_pan.store( std::clamp( pan, -1.0f, 1.0f ), std::memory_order_relaxed );
}

int fe_media_read( void *opaque, uint8_t *buff, int buff_size )
{
	FeInputStream *z = static_cast<FeInputStream *>( opaque );

	size_t bytes_read = z->read( buff, buff_size ).value_or(0);

	if ( bytes_read == 0 )
		return AVERROR_EOF;

	return bytes_read;
}

// whence: SEEK_SET, SEEK_CUR, SEEK_END, and AVSEEK_SIZE
size_t fe_media_seek( void *opaque, int64_t offset, int whence )
{
	FeInputStream *z = static_cast<FeInputStream *>( opaque );

	switch ( whence )
	{
	case AVSEEK_SIZE:
		return z->getSize().value_or(0);

	case SEEK_CUR:
		if ( auto pos = z->tell() )
			return z->seek( *pos + static_cast<size_t>( offset )).value_or(0);
		else
			return 0;

	case SEEK_END:
		if ( auto size = z->getSize() )
			return z->seek( *size + static_cast<size_t>( offset )).value_or(0);
		else
			return 0;

	case SEEK_SET:
	default:
		return z->seek( static_cast<size_t>( offset )).value_or(0);
	}
}

bool FeMedia::open( const std::string &archive,
	const std::string &name )
{
	FeInputStream *s = NULL;

	if ( !archive.empty() )
	{
		FeZipStream *z = new FeZipStream( archive );

		if ( !z->open( name ))
		{
			// Error opening specified filename. Try to correct
			// in case filname is in a subdir of the archive
			std::string temp;
			if ( get_archive_filename_with_base( temp, archive, name ))
			{
				z->open( temp );
			}
			else
			{
				delete s;
				return false;
			}
		}

		s = z;
	}
	else
	{
		FeFileInputStream *file = new FeFileInputStream( name );
		if ( !file->isOpen() )
		{
			if ( !m_imp->m_open_async || !m_imp->m_stop )
				FeLog() << "Error opening input file: " << name << ": " << std::strerror( errno ) << std::endl;
			delete file;
			return false;
		}
		s = file;
	}

	m_imp->m_format_ctx = avformat_alloc_context();
	if ( m_imp->m_open_async )
	{
		m_imp->m_format_ctx->interrupt_callback.callback = &fe_media_interrupt;
		m_imp->m_format_ctx->interrupt_callback.opaque = m_imp;
	}

	size_t avio_ctx_buffer_size = 4096;
	uint8_t *avio_ctx_buffer = (uint8_t *)av_malloc( avio_ctx_buffer_size
			+ AV_INPUT_BUFFER_PADDING_SIZE );

	memset( avio_ctx_buffer + avio_ctx_buffer_size,
		0,
		AV_INPUT_BUFFER_PADDING_SIZE );

	m_imp->m_io_ctx = avio_alloc_context( avio_ctx_buffer,
		avio_ctx_buffer_size, 0, s, &fe_media_read,
		NULL, reinterpret_cast<int64_t (*)( void*, int64_t, int )>( fe_media_seek ));

	m_imp->m_format_ctx->pb = m_imp->m_io_ctx;

	if ( avformat_open_input( &m_imp->m_format_ctx, name.c_str(), NULL, NULL ) < 0 )
	{
		if ( !m_imp->m_open_async || !m_imp->m_stop )
			FeLog() << "Error opening input file: " << name << std::endl;
		return false;
	}

	if ( avformat_find_stream_info( m_imp->m_format_ctx, NULL ) < 0 )
	{
		if ( !m_imp->m_open_async || !m_imp->m_stop )
			FeLog() << "Error finding stream information in input file: "
					<< FORMAT_CTX_URL << std::endl;
		return false;
	}
	if ( m_imp->m_open_async && m_imp->m_stop )
		return false;

	m_audio_effects->reset_all();

	if ( m_imp->m_type & Audio )
	{
		int stream_id( -1 );
		FeAVCodec *dec;

		stream_id = av_find_best_stream( m_imp->m_format_ctx, AVMEDIA_TYPE_AUDIO,
			-1, -1, &dec, 0 );

		if ( stream_id >= 0 )
		{

			AVCodecContext *codec_ctx;
			codec_ctx = avcodec_alloc_context3( NULL );

			avcodec_parameters_to_context( codec_ctx, m_imp->m_format_ctx->streams[stream_id]->codecpar );

			if ( avcodec_open2( codec_ctx, dec, NULL ) < 0 )
			{
				FeLog() << "Could not open audio decoder for file: "
					<< FORMAT_CTX_URL << std::endl;
				avcodec_free_context( &codec_ctx );
			}
			else
			{
				m_audio = new FeAudioImp();
				m_audio->stream_id = stream_id;
				m_audio->codec_ctx = codec_ctx;
				m_audio->codec = dec;
				m_audio->at_end = false;
				clear_pending_audio();
				m_sample_filter = m_audio_effects->get_effect<FeAudioSampleFilter>();
				if ( m_sample_filter )
					m_sample_filter->configure();
			}
		}
	}

	if ( m_imp->m_type & Video )
	{
		int av_result( -1 );
		int stream_id( -1 );
		FeAVCodec *dec;

		stream_id = av_find_best_stream( m_imp->m_format_ctx, AVMEDIA_TYPE_VIDEO,
					-1, -1, &dec, 0 );

		// Force libvpx decoders for VP8/VP9 content to get alpha support
		if ( stream_id >= 0 )
		{
			AVCodecID codec_id = m_imp->m_format_ctx->streams[stream_id]->codecpar->codec_id;

			if ( codec_id == AV_CODEC_ID_VP8 )
			{
				FeAVCodec *libvpx_dec = avcodec_find_decoder_by_name( "libvpx" );
				if ( libvpx_dec ) dec = libvpx_dec;
			}
			else if ( codec_id == AV_CODEC_ID_VP9 )
			{
				FeAVCodec *libvpx_dec = avcodec_find_decoder_by_name( "libvpx-vp9" );
				if ( libvpx_dec ) dec = libvpx_dec;
			}

		}

		if (( stream_id >= 0 ) && fe_is_attached_picture_stream( m_imp->m_format_ctx->streams[stream_id] ))
		{
			stream_id = -1;
		}

		if ( stream_id < 0 )
		{
			FeLog() << "No video stream found, file: "
				<< FORMAT_CTX_URL << std::endl;
		}
		else
		{

			AVCodecContext *codec_ctx;
			codec_ctx = avcodec_alloc_context3( NULL );

			avcodec_parameters_to_context( codec_ctx, m_imp->m_format_ctx->streams[stream_id]->codecpar );

			codec_ctx->workaround_bugs = FF_BUG_AUTODETECT;

			// Note also: http://trac.ffmpeg.org/ticket/4404
			codec_ctx->thread_count=1;

			av_result = avcodec_open2( codec_ctx, dec, NULL );
			if ( av_result < 0 )
			{
				FeLog() << "Could not open video decoder for file: "
					<< FORMAT_CTX_URL << std::endl;
				avcodec_free_context( &codec_ctx );
			}

			if ( av_result >=0 )
			{
				m_video = new FeVideoImp( this );

				m_video->stream_id = stream_id;
				m_video->codec_ctx = codec_ctx;

				m_video->codec = dec;
				AVStream *stream = m_imp->m_format_ctx->streams[stream_id];
				m_video->time_base = stream->time_base;
				m_video->start_time = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
				const double frame_rate = av_q2d( av_guess_frame_rate( m_imp->m_format_ctx, stream, NULL ) );
				if ( frame_rate > 0 )
					m_video->frame_duration = fe_seconds( 1.0 / frame_rate );
				m_imp->m_multiframe = stream->nb_frames > 1 ||
					stream->codecpar->codec_id == AV_CODEC_ID_APNG ||
					stream->codecpar->codec_id == AV_CODEC_ID_GIF;

				if ( codec_ctx->sample_aspect_ratio.num != 0 )
					m_aspect_ratio = av_q2d( codec_ctx->sample_aspect_ratio );
				if ( m_imp->m_format_ctx->streams[stream_id]->sample_aspect_ratio.num != 0 )
					m_aspect_ratio = av_q2d( m_imp->m_format_ctx->streams[stream_id]->sample_aspect_ratio );

				m_video->disptex_width = codec_ctx->width;
				m_video->disptex_height = codec_ctx->height;

				m_video->init_rgba_buffer();
			}
		}
	}

	if ( !m_video && !m_audio )
		return false;

	const AVStream *stream = m_imp->m_format_ctx->streams[m_video ? m_video->stream_id : m_audio->stream_id];
	if ( stream->duration != AV_NOPTS_VALUE && stream->duration > 0 )
		m_imp->m_duration = fe_seconds( stream->duration * av_q2d( stream->time_base ) );
	else if ( m_imp->m_format_ctx->duration != AV_NOPTS_VALUE && m_imp->m_format_ctx->duration > 0 )
		m_imp->m_duration = fe_seconds( static_cast<double>( m_imp->m_format_ctx->duration ) / AV_TIME_BASE );
	return true;
}

void FeMedia::open_async( const std::string &archive, const std::string &name, bool new_effects )
{
	// Capture frontend/display state in the constructor. The worker owns all
	// file probing, codec setup and audio stream creation until publication.
	if ( !m_imp->m_counted.exchange( true ) )
		++active_media_count;
	m_imp->m_stop = false;
	m_imp->m_open_async = true;
	m_imp->m_new_effects = new_effects;
	m_imp->m_open_result = 0;
	static FeMediaWorkerPool opener( std::max( 1u, std::min( 8u, std::thread::hardware_concurrency() / 2 ) ) );
	m_imp->m_open_task = opener.submit( std::packaged_task<void()>(
		std::bind( &FeMedia::open_thread, this, archive, name ) ) );
}

int FeMedia::get_open_result() const
{
	return m_imp->m_open_result.load( std::memory_order_acquire );
}

void FeMedia::open_thread( std::string archive, std::string name )
{
	bool opened = false;
	{
		FeMediaDecodeLock decode_lock( m_imp->m_stop, false, m_imp->m_wake );
		if ( decode_lock.acquired() )
		{
			if ( m_imp->m_new_effects )
				m_audio_effects = FeAudioEffectsManager::create_media( m_imp->m_media_volume, m_imp->m_normalise );
			if ( !m_imp->m_stop )
				opened = open( archive, name );
			// Publish a usable first frame, avoiding a black placeholder upload
			// and a second GPU allocation immediately after navigation.
			while ( opened && m_video && !m_video->at_end && !m_imp->m_stop && !m_video->frames_pending() )
			{
				const int result = m_video->decode_frame( m_imp->m_read_eof );
				if ( result == 0 )
				{
					if ( !m_video->queue_frame() )
						m_video->at_end = true;
				}
				else if ( result != AVERROR( EAGAIN ) )
				{
					if ( result != AVERROR_EOF && !m_imp->m_stop )
					{
						char error[256];
						av_strerror( result, error, sizeof( error ) );
						FeLog() << "Error decoding video: " << FORMAT_CTX_URL << ": " << error << std::endl;
					}
					m_video->at_end = true;
				}
				else
					read_packet();
			}
			if ( opened && m_video && m_video->at_end && !m_video->frames_pending() )
			{
				if ( !m_imp->m_stop ) FeLog() << "No video frames in input file: " << name << std::endl;
				opened = false;
			}
			if ( opened && m_video && !m_imp->m_stop )
			{
				// Pin the first decoded frame before publication, independently of
				// its timestamp. Preparation must not need a running playback clock.
				std::lock_guard<std::mutex> lock( m_video->m_image_mutex );
				m_video->m_displayed_frame = m_video->m_ready_frames.front();
				m_video->m_ready_frames.pop_front();
				m_video->frame_serial.store( 1, std::memory_order_release );
			}
			if ( opened && !m_imp->m_stop && m_audio && !ensure_audio_stream() )
				m_audio->at_end = true;
		}
	}
	if ( opened && !m_imp->m_stop )
		m_imp->m_producer_task = m_imp->m_producers->submit( std::packaged_task<void()>(
			std::bind( &FeMedia::await_play_thread, this ) ) );
	else
	{
		m_imp->close();
		opened = false;
	}
	m_imp->m_open_result.store( opened ? 1 : -1, std::memory_order_release );
	FeImageLoader::get_ref().notify_loaded();
}

void FeMedia::await_play_thread()
{
	if ( !SDL_SetCurrentThreadPriority( SDL_THREAD_PRIORITY_LOW ) )
		FeDebug() << "Unable to lower media loading priority: " << SDL_GetError() << std::endl;
	std::unique_lock<std::mutex> lock( m_imp->m_mutex );
	while ( !m_imp->m_stop && !m_imp->m_restart )
		m_imp->m_wake.wait( lock );
	if ( m_imp->m_stop )
	{
		lock.unlock();
		if ( m_imp->m_close_input )
			m_imp->close();
		return;
	}
	m_imp->m_restart = false;
	lock.unlock();
	media_thread();
}

bool FeMedia::read_packet()
{
	if ( m_imp->m_read_eof || m_imp->m_stop )
		return false;

	AVPacket *packet = av_packet_alloc();
	if ( !packet )
	{
		FeLog() << "Error allocating media packet: " << FORMAT_CTX_URL << std::endl;
		m_imp->m_read_eof = true;
		return false;
	}
	const int result = av_read_frame( m_imp->m_format_ctx, packet );
	if ( result < 0 )
	{
		if ( result != AVERROR_EOF && !m_imp->m_stop )
		{
			char error[256];
			av_strerror( result, error, sizeof( error ) );
			FeLog() << "Error reading media: " << FORMAT_CTX_URL << ": " << error << std::endl;
		}
		m_imp->m_read_eof = true;
		av_packet_free( &packet );
		return false;
	}

	if ( m_audio && !m_audio->at_end && packet->stream_index == m_audio->stream_id )
		m_audio->push_packet( packet );
	else if ( m_video && !m_video->at_end && packet->stream_index == m_video->stream_id )
		m_video->push_packet( packet );
	else
		av_packet_free( &packet );
	return true;
}

bool FeMedia::pump_audio()
{
	if ( !m_audio )
		return false;
	if ( m_audio_stream.is_stale() )
	{
		m_audio_stream.destroy();
		FeDebug() << "Reopening media audio stream after device change." << std::endl;
	}
	if ( !ensure_audio_stream() )
	{
		m_audio->at_end = true;
		clear_pending_audio();
		m_imp->m_audio_clock_end = -1;
		return false;
	}

	bool progress = false;
	while ( !m_imp->m_stop && m_audio_stream.queued_frames() < FE_MEDIA_AUDIO_QUEUE_TARGET_FRAMES )
	{
		if ( !m_audio_pending_samples.empty() )
		{
			if ( !queue_pending_audio( m_audio->processed_samples ) )
			{
				FeLog() << "Error queueing media audio: " << SDL_GetError() << std::endl;
				m_audio->at_end = true;
				clear_pending_audio();
				m_imp->m_audio_clock_end = -1;
				return false;
			}
			progress = true;
			if ( !m_audio_pending_samples.empty() )
				break;
		}
		if ( m_audio->at_end )
			break;

		const int result = m_audio->decode_frame( m_imp->m_read_eof );
		if ( result == AVERROR( EAGAIN ) )
			break;
		m_audio->decoded_samples.clear();
		if ( result == 0 || result == AVERROR_EOF )
		{
			if ( !m_audio->process_frame( result == 0 ? m_audio->frame : NULL, m_audio->decoded_samples ) )
			{
				m_audio->at_end = true;
				break;
			}
			append_pending_audio( m_audio->decoded_samples );
		}
		else
		{
			char error[256];
			av_strerror( result, error, sizeof( error ) );
			FeLog() << "Error decoding audio: " << FORMAT_CTX_URL << ": " << error << std::endl;
			m_audio->at_end = true;
		}
		progress = true;
	}
	return progress;
}

int fe_media_interrupt( void *opaque )
{
	return static_cast<FeMediaImp *>( opaque )->m_stop ? 1 : 0;
}

void FeMedia::media_thread()
{
	if ( !SDL_SetCurrentThreadPriority( m_imp->m_open_async ? SDL_THREAD_PRIORITY_LOW : SDL_THREAD_PRIORITY_NORMAL ) )
		FeDebug() << "Unable to set media playback priority: " << SDL_GetError() << std::endl;
	// Producers can use every idle core, but must yield to presentation and
	// the audio device when their frame deadlines arrive together.
	if ( !SDL_SetCurrentThreadPriority( SDL_THREAD_PRIORITY_LOW ) )
		FeDebug() << "Unable to lower media thread priority: " << SDL_GetError() << std::endl;
	m_imp->m_format_ctx->interrupt_callback.callback = &fe_media_interrupt;
	m_imp->m_format_ctx->interrupt_callback.opaque = m_imp;
	while ( !m_imp->m_stop )
	{
		if ( m_imp->m_rewind )
		{
			const int stream_id = m_video ? m_video->stream_id : m_audio->stream_id;
			if ( av_seek_frame( m_imp->m_format_ctx, stream_id, 0, AVSEEK_FLAG_BACKWARD ) < 0 )
			{
				if ( !m_imp->m_stop )
					FeLog() << "Error rewinding media: " << FORMAT_CTX_URL << std::endl;
				m_imp->m_stop = true;
				break;
			}
			m_imp->m_rewind = false;
		}

		float applied_volume = getVolume();
		std::ignore = m_audio_stream.set_gain( applied_volume / 100.0f );
		unsigned int video_frames = 0;
		std::int64_t audio_clock_time = 0;
		while ( !m_imp->m_stop )
		{
			bool progress = false;
			if ( applied_volume != getVolume() )
			{
				applied_volume = getVolume();
				std::ignore = m_audio_stream.set_gain( applied_volume / 100.0f );
			}

			const int queued = m_audio_stream.queued_frames();
			const bool need_audio = m_audio && queued <= FE_MEDIA_AUDIO_QUEUE_LOW_FRAMES &&
				( !m_audio->at_end || !m_audio_pending_samples.empty() );
			if ( need_audio && ( !m_audio->needs_packet || !m_audio_pending_samples.empty() || m_imp->m_read_eof ) )
			{
				FeMediaDecodeLock decode_lock( m_imp->m_stop, true, m_imp->m_wake );
				if ( !decode_lock.acquired() )
					break;
				progress = pump_audio();
			}

			// SDL consumes PCM in blocks. Follow its long-term clock without
			// turning every block boundary into a video timing discontinuity.
			if ( m_imp->m_audio_frames > 0 && m_imp->m_audio_clock_end >= 0 )
			{
				const std::uint64_t remaining = static_cast<std::uint64_t>( m_audio_stream.queued_frames() );
				const std::uint64_t played = m_imp->m_audio_frames - std::min( remaining, m_imp->m_audio_frames );
				const bool ended = m_audio->at_end && m_audio_pending_samples.empty() && remaining == 0;
				const int rate = FeSdlAudioBackend::get().sample_rate();
				const std::int64_t elapsed = m_imp->m_timer.getElapsedTime().asMicroseconds();
				const std::int64_t offset = static_cast<std::int64_t>( played * 1000000 / rate ) - elapsed;
				const std::int64_t previous = m_imp->m_audio_clock_offset.load( std::memory_order_relaxed );
				const std::int64_t interval = std::min<std::int64_t>( elapsed - audio_clock_time, 1000000 );
				// Average block-sized measurement noise over one second. Only
				// startup or an actual underrun needs an immediate new anchor.
				m_imp->m_audio_clock_offset = ( m_imp->m_audio_clock_end == 0 || ( remaining == 0 && !ended ) )
					? offset : previous + ( offset - previous ) * interval / 1000000;
				audio_clock_time = elapsed;
				// Keep advancing any video tail after the last PCM has drained.
				m_imp->m_audio_clock_end.store( ended ? -1 :
					static_cast<std::int64_t>( m_imp->m_audio_frames * 1000000 / rate ), std::memory_order_release );
			}
			else if ( m_audio && m_audio->at_end )
				m_imp->m_audio_clock_end = -1;

			const bool frame_room = m_video && m_video->has_frame_room();
			const bool need_video = frame_room && !m_video->at_end;
			if ( need_video && ( !m_video->needs_packet || m_imp->m_read_eof ) )
			{
				FeMediaDecodeLock decode_lock( m_imp->m_stop, false, m_imp->m_wake );
				if ( !decode_lock.acquired() )
					break;
				const int result = m_video->decode_frame( m_imp->m_read_eof );
				if ( result == 0 )
				{
					if ( !m_video->queue_frame() )
						m_video->at_end = true;
					++video_frames;
					progress = true;
				}
				else if ( result != AVERROR( EAGAIN ) )
				{
					if ( result != AVERROR_EOF )
					{
						char error[256];
						av_strerror( result, error, sizeof( error ) );
						FeLog() << "Error decoding video: " << FORMAT_CTX_URL << ": " << error << std::endl;
					}
					m_video->at_end = true;
					progress = true;
				}
			}

			const bool need_packet = ( need_audio && m_audio->needs_packet && !m_audio->at_end ) ||
				( need_video && m_video->needs_packet && !m_video->at_end );
			if ( need_packet && !m_imp->m_read_eof &&
				( !m_audio || m_audio->at_end || m_audio->has_packet_room() ) &&
				( !m_video || m_video->at_end || m_video->has_packet_room() ) )
			{
				std::ignore = read_packet();
				progress = true;
			}

			const bool audio_done = !m_audio ||
				( m_audio->at_end && m_audio_pending_samples.empty() && m_audio_stream.queued_frames() == 0 );
			const bool video_done = !m_video || ( m_video->at_end && !m_video->frames_pending() );
			if ( audio_done && video_done )
				break;
			if ( progress )
				continue;

			FeTime delay = m_video ? m_video->next_frame_delay() : fe_milliseconds( 50 );
			if ( m_audio )
			{
				const int headroom = m_audio_stream.queued_frames() - FE_MEDIA_AUDIO_QUEUE_LOW_FRAMES;
				const FeTime audio_delay = headroom > 0
					? fe_seconds( static_cast<double>( headroom ) / FeSdlAudioBackend::get().sample_rate() )
					: fe_milliseconds( 10 );
				delay = std::min( delay, audio_delay );
			}
			std::unique_lock<std::mutex> lock( m_imp->m_mutex );
			if ( !m_imp->m_stop )
				m_imp->m_wake.wait_for( lock, std::chrono::microseconds( std::max<std::int64_t>( 1000, delay.asMicroseconds() ) ) );
		}

		if ( m_imp->m_stop )
			break;
		fe_log_threadsafe( std::string( "End media playback - " ) + FORMAT_CTX_URL
			+ " - decoded video frames=" + as_str( static_cast<std::size_t>( video_frames ) ) );
		// Publish EOF only after all producer work is finished. play() resets
		// the clock under this mutex before releasing us to rewind.
		std::unique_lock<std::mutex> lock( m_imp->m_mutex );
		m_imp->m_playing = false;
		while ( !m_imp->m_stop && !m_imp->m_restart )
			m_imp->m_wake.wait( lock );
		if ( m_imp->m_stop )
			break;
		m_imp->m_restart = false;
		lock.unlock();
		reset_decoder();
		m_imp->m_rewind = true;
	}

	if ( m_imp->m_stop )
		m_audio_stream.clear();
	m_imp->m_playing = false;
	fe_log_threadsafe( std::string( "End Media Thread - " ) + FORMAT_CTX_URL );
	// Retired decoders can take time to destroy on the reaper. Release their
	// input files here so that queued destruction cannot exhaust file handles.
	if ( m_imp->m_close_input )
		m_imp->close();
}

bool FeMedia::tick()
{
	if ( m_sample_filter )
	{
		// Use the published playback clock; the producer owns SDL's audio queue.
		const std::uint64_t played = static_cast<std::uint64_t>( get_video_time().asMicroseconds() )
			* FeSdlAudioBackend::get().sample_rate() / 1000000;
		m_sample_filter->update_sample( played );
	}
	return m_video && m_video->tick();
}

bool FeMedia::get_video_frame_dimensions( unsigned int &width, unsigned int &height )
{
	return m_video && m_video->get_rgba_frame_dimensions( width, height );
}

bool FeMedia::copy_video_frame_rgba( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height )
{
	return m_video && m_video->copy_rgba_frame( pixels, width, height );
}

bool FeMedia::copy_video_frame_rgba_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height )
{
	return m_video && m_video->copy_rgba_frame_to( pixels, pixel_count, width, height );
}

std::shared_ptr<const unsigned char> FeMedia::pin_video_frame( unsigned int &width, unsigned int &height, bool blocking )
{
	if ( !m_video ) return {};
	std::unique_lock<std::mutex> lock( m_video->m_image_mutex, std::defer_lock );
	if ( blocking ) lock.lock();
	else lock.try_lock();
	if ( !lock.owns_lock() || m_video->m_displayed_frame < 0 || !m_video->get_rgba_frame_dimensions( width, height ) ) return {};
	return m_video->m_frames[m_video->m_displayed_frame].pixels;
}

std::shared_ptr<FeVideoTransfer> FeMedia::pin_video_transfer( unsigned int &width, unsigned int &height )
{
	// Displayed storage is pinned until the next frontend tick.
	if ( !m_video || m_video->m_displayed_frame < 0 || !m_video->get_rgba_frame_dimensions( width, height ) ) return {};
	return m_video->m_frames[m_video->m_displayed_frame].transfer;
}

bool FeMedia::video_frame_is_opaque() const
{
	// Displayed frame storage is owned by the frontend until the next tick.
	return m_video && m_video->m_displayed_frame >= 0 && m_video->m_frames[m_video->m_displayed_frame].opaque;
}

void FeMedia::clear_video_frame()
{
	if ( m_video )
		m_video->clear_rgba_frame();
}

unsigned long long FeMedia::get_video_frame_serial() const
{
	return m_video
		? m_video->frame_serial.load( std::memory_order_acquire )
		: 0;
}




bool FeMedia::is_supported_media_file( const std::string &filename )
{
	// Work around for FFmpeg not recognizing certain file extensions
	// that it supports (xmv reported as of Dec 2015)
	//
	size_t pos = filename.find_last_of( '.' );
	if ( pos != std::string::npos )
	{
		std::string f = filename.substr( pos + 1 );
		std::transform( f.begin(), f.end(), f.begin(), ::tolower );
		// Known format names are independent of the filename. Artwork lookup
		// checks these repeatedly for every tile, often twice per selection.
		static std::mutex mutex;
		static std::map<std::string, bool> formats;
		{
			std::lock_guard<std::mutex> lock( mutex );
			auto found = formats.find( f );
			if ( found == formats.end() )
				found = formats.emplace( f, av_guess_format( f.c_str(), NULL, NULL ) != NULL ).first;
			if ( found->second ) return true;
		}
		return ( av_guess_format( f.c_str(), filename.c_str(), NULL ) != NULL );
	}

	return ( av_guess_format( NULL, filename.c_str(), NULL ) != NULL );
}

bool FeMedia::is_multiframe() const
{
	return m_video && m_imp->m_multiframe;
}

float FeMedia::get_aspect_ratio() const
{
	return m_aspect_ratio;
}

FeTime FeMedia::get_duration() const
{
	return m_imp->m_duration;
}

FeAudioVisualiser* FeMedia::get_audio_visualiser() const
{
	return m_audio_effects->get_effect<FeAudioVisualiser>();
}

float FeMedia::get_vu_left()
{
	auto* visualiser = get_audio_visualiser();
	return visualiser ? visualiser->get_vu_left() : 0.0f;
}

float FeMedia::get_vu_right()
{
	auto* visualiser = get_audio_visualiser();
	return visualiser ? visualiser->get_vu_right() : 0.0f;
}

float FeMedia::get_sample() const
{
	return m_sample_filter ? m_sample_filter->get_sample() : 0.0f;
}

float FeMedia::get_sample_left() const
{
	return m_sample_filter ? m_sample_filter->get_sample_left() : 0.0f;
}

float FeMedia::get_sample_right() const
{
	return m_sample_filter ? m_sample_filter->get_sample_right() : 0.0f;
}

float FeMedia::get_vu_mono()
{
	auto* visualiser = get_audio_visualiser();
	return visualiser ? visualiser->get_vu_mono() : 0.0f;
}

const std::vector<float> *FeMedia::get_fft_mono_ptr()
{
	auto* visualiser = get_audio_visualiser();
	if ( visualiser )
		return visualiser->get_fft_mono_ptr();
	return nullptr;
}

const std::vector<float> *FeMedia::get_fft_left_ptr()
{
	auto* visualiser = get_audio_visualiser();
	if ( visualiser )
		return visualiser->get_fft_left_ptr();
	return nullptr;
}

const std::vector<float> *FeMedia::get_fft_right_ptr()
{
	auto* visualiser = get_audio_visualiser();
	if ( visualiser )
		return visualiser->get_fft_right_ptr();
	return nullptr;
}

void FeMedia::set_fft_bands( int count )
{
	auto* visualiser = get_audio_visualiser();
	if ( visualiser )
		visualiser->set_fft_bands( count );
}

int FeMedia::get_fft_bands() const
{
	auto* visualiser = get_audio_visualiser();
	if ( visualiser )
		return visualiser->get_fft_bands();

	return 32;
}
