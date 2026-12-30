#include "fe_resource_cache.hpp"
#include "fe_base.hpp"
#include "image_loader.hpp"
#include "fe_present.hpp"
#include "fe_util.hpp"
#include "fe_glslang.hpp"
#include <fstream>

#include <condition_variable>
#include <atomic>
#include <deque>
#include <list>
#include <map>
#include <mutex>
#include <thread>
#include <utility>
#include <glslang/SPIRV/spirv.hpp11>
#include <array>
#include <cmath>
#include <limits>
#include <cstring>
#include <algorithm>
#include <chrono>

const FeFont &FeFontContainer::get_font() const
{
	if ( !m_cache_key.empty() ) FeResourceCache::get().update( FeResourceCache::Font, m_cache_key, this,
		m_font.memory_bytes() + m_font_binary_data.capacity() + sizeof( FeFontContainer ) );
	return m_font;
}

std::shared_ptr<FeFontContainer> FeFontContainer::acquire( const std::string &filename, bool wait )
{
	auto &cache = FeResourceCache::get();
	const std::string key = filename + "|" + std::to_string( get_file_mtime( filename ) );
	auto font = cache.find<FeFontContainer>( FeResourceCache::Font, key );
	if ( !font ) font = std::static_pointer_cast<FeFontContainer>( cache.acquire(
		FeResourceCache::Font, key, std::make_shared<FeFontContainer>() ) );
	if ( !font->m_started.exchange( true ) ) cache.submit( [font, filename, key]
	{
		font->m_cache_key = key;
		try { font->set_font( filename ); }
		catch ( const std::exception &error ) { FeLog() << "Error preparing font: " << filename << ": " << error.what() << std::endl; }
		{
			std::lock_guard<std::mutex> lock( font->m_load_mutex );
			font->m_loaded.store( true, std::memory_order_release );
		}
		font->m_load_ready.notify_all();
		FeResourceCache::get().update( FeResourceCache::Font, key, font.get(), sizeof( FeFontContainer ) );
	} );
	if ( wait )
	{
		std::unique_lock<std::mutex> lock( font->m_load_mutex );
		font->m_load_ready.wait( lock, [&]{ return font->m_loaded.load( std::memory_order_acquire ); } );
	}
	return font;
}

void FeAudioResource::wait()
{
	std::unique_lock<std::mutex> lock( mutex );
	loaded.wait( lock, [this]{ return ready.load( std::memory_order_acquire ); } );
}

std::shared_ptr<FeAudioResource> fe_get_audio_resource( const std::string &filename )
{
	auto &cache = FeResourceCache::get();
	std::string key = filename + "|" + std::to_string( get_file_mtime( filename ) );
	auto resource = cache.find<FeAudioResource>( FeResourceCache::Audio, key );
	if ( resource && resource->ready.load( std::memory_order_acquire ) && resource->failed )
	{
		resource = std::make_shared<FeAudioResource>();
		cache.put( FeResourceCache::Audio, key, resource, 0 );
	}
	if ( !resource ) resource = std::static_pointer_cast<FeAudioResource>(
		cache.acquire( FeResourceCache::Audio, key, std::make_shared<FeAudioResource>() ) );
	if ( !resource->started.exchange( true ) ) cache.submit( [resource, filename, key]
	{
		try
		{
			resource->failed = !fe_decode_audio_file_to_buffer( filename, resource->buffer );
		}
		catch ( const std::exception &error )
		{
			resource->failed = true;
			FeLog() << "Error preparing audio file: " << filename << ": " << error.what() << std::endl;
		}
		if ( resource->failed ) FeLog() << "Error loading audio file: " << filename << std::endl;
		{
			std::lock_guard<std::mutex> lock( resource->mutex );
			resource->ready.store( true, std::memory_order_release );
		}
		resource->loaded.notify_all();
		FeResourceCache::get().update( FeResourceCache::Audio, key, resource.get(),
			resource->buffer.samples.capacity() * sizeof( float ) + sizeof( FeAudioResource ) );
	} );
	return resource;
}

FeImageCache::FeImageCache( std::size_t bytes ) : m_max_bytes( bytes ) {}
FeImageCache::~FeImageCache()
{
	for ( auto &item : m_items ) FeImageLoader::get_ref().release_entry( &item.second );
}

void FeImageCache::put( const std::string &key, const std::shared_ptr<FeImageLoaderEntry> &value )
{
	auto found = m_entries.find( key );
	if ( found != m_entries.end() )
	{
		if ( found->second->second != value )
		{
			FeImageLoader::get_ref().release_entry( &found->second->second );
			found->second->second = value;
		}
		m_items.splice( m_items.begin(), m_items, found->second );
	}
	else
	{
		m_items.emplace_front( key, value );
		m_entries[key] = m_items.begin();
	}
	prune();
}

bool FeImageCache::get( const std::string &key, std::shared_ptr<FeImageLoaderEntry> *value )
{
	auto found = m_entries.find( key );
	if ( found == m_entries.end() || found->second->second->m_canceled ) return false;
	m_items.splice( m_items.begin(), m_items, found->second );
	*value = found->second->second;
	return true;
}

void FeImageCache::resize( std::size_t bytes ) { m_max_bytes = bytes; prune(); }
std::size_t FeImageCache::get_max_size() { return m_max_bytes; }
std::size_t FeImageCache::get_count() { return m_items.size(); }
bool FeImageCache::contains( const std::string &key ) { return m_entries.find( key ) != m_entries.end(); }

void FeImageCache::prune( bool unused )
{
	auto bytes = get_size();
	for ( auto it = m_items.end(); it != m_items.begin() && ( unused || !m_max_bytes || bytes > m_max_bytes ); )
	{
		--it;
		auto &textures = it->second->m_textures;
		for ( auto texture = textures.begin(); texture != textures.end() && ( unused || !m_max_bytes || bytes > m_max_bytes ); )
		{
			if ( texture->second.use_count() != 2 || texture->second->status == FeImageTexture::Pending ) { ++texture; continue; }
			if ( texture->second->status == FeImageTexture::Ready ) bytes -= texture->second->bytes;
			texture = textures.erase( texture );
		}
		if ( it->second->gpu_bytes() ) continue;
		m_entries.erase( it->first );
		FeImageLoader::get_ref().release_entry( &it->second );
		it = m_items.erase( it );
	}
}

std::size_t FeImageCache::get_size()
{
	std::size_t bytes = 0;
	for ( const auto &item : m_items ) bytes += item.second->gpu_bytes();
	return bytes;
}

const char *FeImageCache::get_name_at( int pos )
{
	if ( pos < 0 || pos >= static_cast<int>( m_items.size() ) ) return "";
	auto item = m_items.begin();
	std::advance( item, pos );
	return item->second->m_filename.c_str();
}

std::size_t FeImageCache::get_size_at( int pos )
{
	if ( pos < 0 || pos >= static_cast<int>( m_items.size() ) ) return 0;
	auto item = m_items.begin();
	std::advance( item, pos );
	return item->second->gpu_bytes();
}

struct FeResourceCache::Impl
{
	struct Entry
	{
		Item item;
		std::function<std::size_t()> trim;
		unsigned long long version = 0;
	};
	using Key = std::pair<Type, std::string>;
	mutable std::mutex mutex;
	std::mutex pruning;
	std::condition_variable ready, idle;
	std::list<std::shared_ptr<Entry>> lru;
	std::map<Key, decltype(lru)::iterator> entries;
	std::deque<std::function<void()>> jobs;
	std::vector<std::thread> workers;
	std::size_t max_bytes = 0, bytes = 0, running = 0;
	bool stopping = false;
	std::atomic<unsigned long long> version{ 0 };

	void run()
	{
		for ( ;; )
		{
			std::function<void()> job;
			{
				std::unique_lock<std::mutex> lock( mutex );
				ready.wait( lock, [this]{ return stopping || !jobs.empty(); } );
				if ( jobs.empty() ) return;
				job = std::move( jobs.front() );
				jobs.pop_front();
				++running;
			}
			try { job(); }
			catch ( const std::exception &error ) { FeLog() << "Resource worker: " << error.what() << std::endl; }
			job = {};
			FeResourceCache::get().prune();
			{
				std::lock_guard<std::mutex> lock( mutex );
				--running;
				if ( jobs.empty() && !running ) idle.notify_all();
			}
		}
	}
};

FeResourceCache &FeResourceCache::get()
{
	static FeResourceCache cache;
	return cache;
}

FeResourceCache::FeResourceCache() : m_impl( new Impl )
{
	for ( int i = 0; i < 2; ++i ) m_impl->workers.emplace_back( &Impl::run, m_impl.get() );
}

FeResourceCache::~FeResourceCache()
{
	wait();
	clear( Any );
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		m_impl->stopping = true;
	}
	m_impl->ready.notify_all();
	for ( auto &worker : m_impl->workers ) worker.join();
}

std::shared_ptr<void> FeResourceCache::find( Type type, const std::string &key )
{
	std::lock_guard<std::mutex> lock( m_impl->mutex );
	auto found = m_impl->entries.find( { type, key } );
	if ( found == m_impl->entries.end() ) return {};
	m_impl->lru.splice( m_impl->lru.begin(), m_impl->lru, found->second );
	return ( *found->second )->item.value;
}

std::shared_ptr<void> FeResourceCache::acquire( Type type, const std::string &key, std::shared_ptr<void> value )
{
	std::lock_guard<std::mutex> lock( m_impl->mutex );
	auto found = m_impl->entries.find( { type, key } );
	if ( found != m_impl->entries.end() )
	{
		m_impl->lru.splice( m_impl->lru.begin(), m_impl->lru, found->second );
		return ( *found->second )->item.value;
	}
	auto entry = std::make_shared<Impl::Entry>();
	entry->item = { type, key, std::move( value ), 0 };
	m_impl->lru.push_front( entry );
	m_impl->entries[{ type, key }] = m_impl->lru.begin();
	return entry->item.value;
}

void FeResourceCache::update( Type type, const std::string &key, const void *value, std::size_t bytes )
{
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		auto found = m_impl->entries.find( { type, key } );
		if ( found == m_impl->entries.end() ) return;
		auto &entry = *found->second;
		if ( entry->item.value.get() != value ) return;
		if ( entry->item.bytes == bytes ) return;
		m_impl->bytes -= entry->item.bytes;
		entry->item.bytes = bytes;
		m_impl->bytes += bytes;
		++entry->version;
		++m_impl->version;
	}
	prune();
}

unsigned long long FeResourceCache::version() const { return m_impl->version.load(); }

void FeResourceCache::put( Type type, const std::string &key, std::shared_ptr<void> value,
	std::size_t bytes, std::function<std::size_t()> trim )
{
	std::shared_ptr<void> old;
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		auto found = m_impl->entries.find( { type, key } );
		if ( found != m_impl->entries.end() )
		{
			auto &entry = *found->second;
			m_impl->bytes -= entry->item.bytes;
			old = std::move( entry->item.value );
			entry->item.value = std::move( value );
			entry->item.bytes = bytes;
			entry->trim = std::move( trim );
			++entry->version;
			m_impl->lru.splice( m_impl->lru.begin(), m_impl->lru, found->second );
		}
		else
		{
			auto entry = std::make_shared<Impl::Entry>();
			entry->item = { type, key, std::move( value ), bytes };
			entry->trim = std::move( trim );
			m_impl->lru.push_front( std::move( entry ) );
			m_impl->entries[{ type, key }] = m_impl->lru.begin();
		}
		m_impl->bytes += bytes;
	}
	retire( std::move( old ) );
	prune();
}

void FeResourceCache::resize( std::size_t bytes )
{
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		m_impl->max_bytes = bytes;
	}
	prune();
}

std::size_t FeResourceCache::limit() const
{
	std::lock_guard<std::mutex> lock( m_impl->mutex );
	return m_impl->max_bytes;
}

std::size_t FeResourceCache::size() const
{
	std::lock_guard<std::mutex> lock( m_impl->mutex );
	return m_impl->bytes;
}

bool FeResourceCache::get_background_loading() { return FeImageLoader::get_ref().get_background_loading(); }
void FeResourceCache::set_background_loading( bool value ) { FeImageLoader::get_ref().set_background_loading( value ); }
void FeResourceCache::add_image( const char *filename ) { FeImageLoader::get_ref().prefetch_image( filename, false ); }

std::vector<FeResourceCache::Item> FeResourceCache::items( Type type ) const
{
	std::lock_guard<std::mutex> lock( m_impl->mutex );
	std::vector<Item> result;
	for ( const auto &entry : m_impl->lru )
		if ( type == Any || type == entry->item.type ) result.push_back( entry->item );
	return result;
}

void FeResourceCache::prune( bool unused )
{
	// Concurrent insertions may request another trim; none wait behind IO or destruction.
	std::unique_lock<std::mutex> pruning( m_impl->pruning, std::try_to_lock );
	if ( !pruning.owns_lock() ) return;
	std::vector<std::shared_ptr<Impl::Entry>> entries;
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		if ( !unused && m_impl->max_bytes && m_impl->bytes <= m_impl->max_bytes ) return;
		entries.assign( m_impl->lru.rbegin(), m_impl->lru.rend() );
	}
	for ( const auto &entry : entries )
	{
		std::function<std::size_t()> trim;
		std::size_t bytes;
		unsigned long long version;
		{
			std::lock_guard<std::mutex> lock( m_impl->mutex );
			if ( !unused && m_impl->max_bytes && m_impl->bytes <= m_impl->max_bytes ) break;
			trim = entry->trim;
			bytes = entry->item.bytes;
			version = entry->version;
		}
		const std::size_t remaining = trim ? trim() : bytes;
		std::shared_ptr<void> retired;
		{
			std::lock_guard<std::mutex> lock( m_impl->mutex );
			auto found = m_impl->entries.find( { entry->item.type, entry->item.key } );
			if ( found == m_impl->entries.end() || *found->second != entry || entry->version != version ) continue;
			m_impl->bytes -= entry->item.bytes;
			entry->item.bytes = remaining;
			if ( ( trim && !remaining ) || ( !trim && entry->item.value.use_count() == 1 ) )
			{
				retired = std::move( entry->item.value );
				m_impl->lru.erase( found->second );
				m_impl->entries.erase( found );
			}
			else m_impl->bytes += remaining;
		}
		retire( std::move( retired ) );
	}
}

void FeResourceCache::clear( Type type )
{
	std::vector<std::shared_ptr<void>> retired;
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		for ( auto it = m_impl->lru.begin(); it != m_impl->lru.end(); )
		{
			auto &entry = *it;
			if ( type != Any && type != entry->item.type ) { ++it; continue; }
			m_impl->bytes -= entry->item.bytes;
			m_impl->entries.erase( { entry->item.type, entry->item.key } );
			retired.push_back( std::move( entry->item.value ) );
			it = m_impl->lru.erase( it );
		}
	}
	for ( auto &value : retired ) retire( std::move( value ) );
}

void FeResourceCache::submit( std::function<void()> job )
{
	{
		std::lock_guard<std::mutex> lock( m_impl->mutex );
		m_impl->jobs.push_back( std::move( job ) );
	}
	m_impl->ready.notify_one();
}

void FeResourceCache::retire( std::shared_ptr<void> value )
{
	if ( value ) submit( [value = std::move( value )]() mutable { value.reset(); } );
}

void FeResourceCache::wait()
{
	std::unique_lock<std::mutex> lock( m_impl->mutex );
	m_impl->idle.wait( lock, [this]{ return m_impl->jobs.empty() && !m_impl->running; } );
}

// A bounded abstract interpretation of straight-line SPIR-V. A failed or
// unsupported proof leaves the shader's geometry unchanged.
namespace shader_center_proof
{
using Op = spv::Op;
constexpr unsigned max_ids = 512;
constexpr unsigned max_words = 4096;
constexpr unsigned max_steps = 1024;
enum class LaneKind : unsigned char { Unknown, Constant, Finite, U, V };
struct Lane { LaneKind kind = LaneKind::Unknown; float value = 0.f; };
struct Value
{
	std::array<Lane,4> lanes{};
	unsigned char size = 0;
	bool sampler = false;
};
struct Slot
{
	Value value;
	unsigned base = 0;
	int index = -1;
};
Lane constant(float v) { return std::isfinite(v) ? Lane{LaneKind::Constant,v} : Lane{}; }
bool zero(Lane a) { return a.kind==LaneKind::Constant && a.value==0.f; }
bool known(Lane a) { return a.kind==LaneKind::Constant; }
bool finite(Lane a) { return known(a) || a.kind==LaneKind::Finite; }
double bound(Lane a) { return std::abs(double(a.value)); }
Lane bounded(double b)
{
	if (!(b >= 0.0 && b < std::numeric_limits<float>::max()/4.0)) return {};
	return {LaneKind::Finite, std::nextafter(float(b),std::numeric_limits<float>::infinity())};
}
Lane arith(Op op,Lane a,Lane b)
{
	if (!finite(a)||!finite(b))return {};
	switch(op)
	{
	case Op::OpFAdd:
		if(zero(a))return b; if(zero(b))return a;
		return bounded(bound(a)+bound(b));
	case Op::OpFSub:
		if(zero(b))return a;
		if(known(a)&&known(b)&&a.value==b.value)return constant(0);
		return bounded(bound(a)+bound(b));
	case Op::OpFMul:
	case Op::OpVectorTimesScalar:
		if(zero(a)||zero(b))return constant(0);
		if(known(a)&&a.value==1.f)return b;
		if(known(b)&&b.value==1.f)return a;
		return bounded(bound(a)*bound(b));
	case Op::OpFDiv:
		if(!known(b)||b.value==0.f)return {};
		if(zero(a))return constant(0);
		if(b.value==1.f)return a;
		return bounded(bound(a)/bound(b));
	default:return {};
	}
}
Value sized(unsigned n)
{
	Value v; if(n<=4)v.size=static_cast<unsigned char>(n);return v;
}
Value black(float alpha)
{
	Value v=sized(4);v.lanes={constant(0),constant(0),constant(0),constant(alpha)};return v;
}
struct Proof
{
	const uint32_t *words;
	unsigned length, count, steps=0, entry=0, output=0, glsl=0;
	bool sampled=false, wrote=false;
	float alpha;
	std::array<Slot,max_ids> slots{};
	std::array<Value,max_ids> memory{};
	std::array<unsigned,max_ids> functions{}, types{}, pointer_types{}, integers{}, storage{};
	std::array<bool,max_ids> int_type{}, int_known{}, builtin{};
	std::array<int,max_ids> location{}, binding{}, set{};
	Proof(const uint32_t *p,unsigned len,float a): words(p),length(len),count(p[3]),alpha(a)
	{ location.fill(-1);binding.fill(-1);set.fill(-1); }
	bool valid(unsigned id)const{return id>0&&id<count;}
	Value read(unsigned id)const
	{
		if(!valid(id))return {};
		const Slot &s=slots[id]; if(!s.base)return s.value;
		if(!valid(s.base))return {};
		Value v=memory[s.base];
		if(s.index<0)return v;
		if(unsigned(s.index)>=v.size)return {};
		Value scalar=sized(1);scalar.lanes[0]=v.lanes[s.index];return scalar;
	}
	bool store(unsigned id,const Value &v)
	{
		if(!valid(id)||!valid(slots[id].base))return false;
		const Slot &s=slots[id];
		if(storage[s.base]!=unsigned(spv::StorageClass::Function)&&s.base!=output)return false;
		if(s.index<0)memory[s.base]=v;
		else {if(v.size!=1||unsigned(s.index)>=memory[s.base].size)return false;memory[s.base].lanes[s.index]=v.lanes[0];}
		if(s.base==output)wrote=true;
		return true;
	}
	bool result(unsigned id,const Value&v){if(!valid(id))return false;slots[id]={v,0,-1};return true;}
	bool initialize_variable(unsigned id,unsigned sc)
	{
		if(!valid(id))return false;
		slots[id]={{},id,-1};storage[id]=sc;memory[id]={};
		if(sc==unsigned(spv::StorageClass::Input)&&!builtin[id])
		{
			if(location[id]==0){memory[id]=sized(4);memory[id].lanes[0]={LaneKind::U,0};memory[id].lanes[1]={LaneKind::V,0};}
			else if(location[id]==1){memory[id]=sized(4);for(auto &l:memory[id].lanes)l={LaneKind::Finite,1.f};}
		}
		if(sc==unsigned(spv::StorageClass::UniformConstant)&&set[id]==2&&binding[id]==0)memory[id].sampler=true;
		if(sc==unsigned(spv::StorageClass::Output)&&location[id]==0&&!builtin[id]){if(output)return false;output=id;}
		return true;
	}
	Value composite(const uint32_t *ids,unsigned n,unsigned lanes)
	{
		Value out=sized(lanes);unsigned at=0;
		for(unsigned i=0;i<n;++i)
		{
			Value x=read(ids[i]);
			if(!x.size||x.sampler||at+x.size>lanes)return {};
			for(unsigned j=0;j<x.size;++j)out.lanes[at++]=x.lanes[j];
		}
		return at==lanes?out:Value{};
	}
	bool parse()
	{
		bool in_function=false;
		for(unsigned pos=5;pos<length;)
		{
			const uint32_t *w=words+pos;unsigned wc=w[0]>>16;Op op=static_cast<Op>(w[0]&0xffff);
			if(!wc||pos+wc>length)return false;
			if(op==Op::OpFunction)
			{
				if(wc!=5||!valid(w[2]))return false;
				if(functions[w[2]])return false;
				functions[w[2]]=pos+wc;in_function=true;
			}
			else if(op==Op::OpFunctionEnd)in_function=false;
			else if(!in_function)
			{
				switch(op)
				{
				case Op::OpEntryPoint:
					if(wc<4||entry||w[1]!=unsigned(spv::ExecutionModel::Fragment)||!valid(w[2]))return false;
					entry=w[2];break;
				case Op::OpExtInstImport:
					if(wc>=6&&valid(w[1])&&std::memcmp(w+2,"GLSL.std.450",13)==0)glsl=w[1];
					break;
				case Op::OpDecorate:
					if(wc<3||!valid(w[1]))return false;
					if(w[2]==unsigned(spv::Decoration::BuiltIn))builtin[w[1]]=true;
					if(wc==4)
					{
						if(w[2]==unsigned(spv::Decoration::Location))location[w[1]]=int(w[3]);
						if(w[2]==unsigned(spv::Decoration::Binding))binding[w[1]]=int(w[3]);
						if(w[2]==unsigned(spv::Decoration::DescriptorSet))set[w[1]]=int(w[3]);
					}
					break;
				case Op::OpTypeFloat:
					if(wc==3&&valid(w[1])&&w[2]==32)types[w[1]]=1;
					break;
				case Op::OpTypeInt:
					if(wc==4&&valid(w[1])&&w[2]==32)int_type[w[1]]=true;
					break;
				case Op::OpTypeVector:
					if(wc==4&&valid(w[1])&&valid(w[2])&&types[w[2]]==1&&w[3]>=2&&w[3]<=4)types[w[1]]=w[3];
					break;
				case Op::OpTypePointer:
					if(wc==4&&valid(w[1])&&valid(w[3]))pointer_types[w[1]]=w[3];
					break;
				case Op::OpConstant:
					if(wc==4&&valid(w[1])&&valid(w[2]))
					{
						if(int_type[w[1]]){integers[w[2]]=w[3];int_known[w[2]]=true;}
						else if(types[w[1]]==1)
						{
							float f;std::memcpy(&f,w+3,sizeof(f));Value v=sized(1);v.lanes[0]=constant(f);result(w[2],v);
						}
					}
					break;
				case Op::OpConstantComposite:
					if(wc>=4&&valid(w[1])&&valid(w[2]))result(w[2],composite(w+3,wc-3,types[w[1]]));
					break;
				case Op::OpVariable:
					if(wc!=4||!initialize_variable(w[2],w[3]))return false;
					break;
				default:break;
				}
			}
			pos+=wc;
		}
		return entry&&output&&functions[entry];
	}
	bool execute(unsigned f,const Slot *args,unsigned arg_count,unsigned depth,Value &returned)
	{
		if(depth>4||!valid(f)||!functions[f])return false;
		unsigned arg=0,labels=0;
		for(unsigned pos=functions[f];pos<length;)
		{
			if(++steps>max_steps)return false;
			const uint32_t *w=words+pos;unsigned wc=w[0]>>16;Op op=static_cast<Op>(w[0]&0xffff);
			if(!wc||pos+wc>length)return false;
			auto typed=[&](){return wc>=3&&valid(w[1])&&valid(w[2]);};
			auto get=[&](unsigned i){return i<wc?read(w[i]):Value{};};
			auto put=[&](const Value &v){return typed()&&result(w[2],v);};
			switch(op)
			{
			case Op::OpFunctionParameter:
				if(wc!=3||arg>=arg_count||!valid(w[2]))return false;
				slots[w[2]]=args[arg++];break;
			case Op::OpLabel:
				if(++labels!=1||arg!=arg_count)return false;
				break;
			case Op::OpVariable:
				if(wc!=4||w[3]!=unsigned(spv::StorageClass::Function)||!initialize_variable(w[2],w[3]))return false;
				break;
			case Op::OpLoad:
				if(wc!=4||!valid(w[3])||!slots[w[3]].base||!put(get(3)))return false;
				break;
			case Op::OpStore:
				if(wc!=3||!store(w[1],get(2)))return false;
				break;
			case Op::OpAccessChain:
				if(wc!=5||!typed()||!valid(w[3])||!valid(w[4])||!slots[w[3]].base||
				   slots[w[3]].index>=0||!int_known[w[4]]||integers[w[4]]>=4)return false;
				slots[w[2]]=slots[w[3]];slots[w[2]].index=int(integers[w[4]]);break;
			case Op::OpVectorShuffle:
			{
				if(wc<6||!typed()||wc-5!=types[w[1]])return false;
				Value a=get(3),b=get(4),v=sized(types[w[1]]);
				for(unsigned i=0;i<v.size;++i)
				{
					unsigned j=w[5+i];
					if(j<a.size)v.lanes[i]=a.lanes[j];
					else if(j-a.size<b.size)v.lanes[i]=b.lanes[j-a.size];
					else return false;
				}
				if(!put(v))return false;break;
			}
			case Op::OpCompositeConstruct:
				if(!typed()||!put(composite(w+3,wc-3,types[w[1]])))return false;
				break;
			case Op::OpCompositeExtract:
			{
				Value a=get(3),v=sized(1);
				if(wc!=5||w[4]>=a.size)return false;v.lanes[0]=a.lanes[w[4]];
				if(!put(v))return false;break;
			}
			case Op::OpCopyObject:
				if(wc!=4||!put(get(3)))return false;break;
			case Op::OpFAdd: case Op::OpFSub: case Op::OpFMul: case Op::OpFDiv: case Op::OpVectorTimesScalar:
			{
				if(wc!=5||!typed())return false;
				Value a=get(3),b=get(4),v=sized(types[w[1]]);
				if(!v.size||a.size!=v.size||(b.size!=a.size&&!(op==Op::OpVectorTimesScalar&&b.size==1)))return false;
				for(unsigned i=0;i<v.size;++i)v.lanes[i]=arith(op,a.lanes[i],b.lanes[b.size==1?0:i]);
				if(!put(v))return false;break;
			}
			case Op::OpFNegate:
			{
				if(wc!=4)return false;Value v=get(3);
				for(unsigned i=0;i<v.size;++i) { if(known(v.lanes[i]))v.lanes[i].value=-v.lanes[i].value; else if(!finite(v.lanes[i]))v.lanes[i]={}; }
				if(!put(v))return false;break;
			}
			case Op::OpExtInst:
			{
				if(!typed()||wc<6||w[3]!=glsl||!glsl)return false;
				Value a=get(5),v=sized(types[w[1]]);
				if(!v.size||a.size!=v.size)return false;
				if(w[4]==26&&wc==7) // GLSL.std.450 Pow
				{
					Value b=get(6);if(b.size!=v.size)return false;
					for(unsigned i=0;i<v.size;++i)if(zero(a.lanes[i])&&known(b.lanes[i])&&b.lanes[i].value>0.f)v.lanes[i]=constant(0);
				}
				else if(w[4]==46&&wc==8) // GLSL.std.450 FMix
				{
					Value b=get(6),c=get(7);if(b.size!=v.size||(c.size!=v.size&&c.size!=1))return false;
					for(unsigned i=0;i<v.size;++i)
					{
						Lane x=a.lanes[i],y=b.lanes[i],t=c.lanes[c.size==1?0:i];
						if(zero(x)&&zero(y)&&finite(t))v.lanes[i]=constant(0);
						else if(finite(x)&&finite(y)&&zero(t))v.lanes[i]=x;
						else if(finite(x)&&finite(y)&&known(t)&&t.value==1.f)v.lanes[i]=y;
					}
				}
				else return false;
				if(!put(v))return false;break;
			}
			case Op::OpImageSampleImplicitLod:
			{
				if(wc!=5)return false;
				Value sampler=get(3),uv=get(4);
				if(!sampler.sampler||uv.size!=2||uv.lanes[0].kind!=LaneKind::U||uv.lanes[1].kind!=LaneKind::V)return false;
				sampled=true;if(!put(black(alpha)))return false;break;
			}
			case Op::OpFunctionCall:
			{
				if(wc<4||wc-4>8)return false;
				std::array<Slot,8> call{};
				for(unsigned i=0;i<wc-4;++i){if(!valid(w[4+i]))return false;call[i]=slots[w[4+i]];}
				Value r;if(!execute(w[3],call.data(),wc-4,depth+1,r)||!put(r))return false;break;
			}
			case Op::OpReturn:
				return wc==1&&labels==1;
			case Op::OpReturnValue:
				if(wc!=2||labels!=1)return false;returned=get(1);return true;
			default:return false; // Branches, derivatives, writes and unknown operations never get a proof.
			}
			pos+=wc;
		}
		return false;
	}
	bool prove()
	{
		if(!parse())return false;
		Value returned;
		if(!execute(entry,nullptr,0,0,returned)||!sampled||!wrote||memory[output].size!=4)return false;
		return std::all_of(memory[output].lanes.begin(),memory[output].lanes.end(),zero);
	}
};
bool prove_transparent_black(const uint32_t *p,unsigned len,float alpha)
{
	if(!p||len<5||len>max_words||p[0]!=0x07230203||p[3]==0||p[3]>max_ids)return false;
	Proof proof(p,len,alpha);return proof.prove();
}
unsigned classify(const std::vector<Uint8> &code)
{
	if ( code.empty() || code.size() % sizeof(uint32_t) != 0 || code.size() > max_words*sizeof(uint32_t) ) return 0;
	std::array<uint32_t,max_words> words;
	std::memcpy( words.data(), code.data(), code.size() );
	const unsigned count = static_cast<unsigned>(code.size()/sizeof(uint32_t));
	return (prove_transparent_black(words.data(),count,0.f) ? 1u : 0u) |
		(prove_transparent_black(words.data(),count,1.f) ? 2u : 0u);
}
}

namespace
{
	std::string join_path( const std::string &base, const std::string &suffix )
	{
		if ( base.empty() )
			return suffix;

		const char last = base[ base.size() - 1 ];
		if ( last == '/' || last == '\\' )
			return base + suffix;

		return base + "/" + suffix;
	}

	std::string get_base_path()
	{
		return get_program_path();
	}

	std::string get_shader_cache_base_path()
	{
#if !defined( SDL_PLATFORM_WINDOWS )
		return absolute_path( clean_path( std::string( FE_DEFAULT_CFG_PATH ) + FE_CACHE_SUBDIR ) );
#else
		return join_path( get_base_path(), FE_CACHE_SUBDIR );
#endif
	}

	struct ShaderCompileCacheEntry
	{
		std::string key;
		std::atomic<bool> started{ false }, ready{ false };
		std::mutex mutex;
		std::condition_variable loaded;
		bool compile_failed;
		ShaderBlob blob;

		ShaderCompileCacheEntry()
			: compile_failed( false )
		{
		}
	};

	bool file_exists( const std::string &path )
	{
		std::ifstream stream( path.c_str(), std::ios::binary );
		return stream.good();
	}

	bool read_binary_file( const std::string &path, std::vector<Uint8> &code )
	{
		std::ifstream stream( path.c_str(), std::ios::binary );
		if ( !stream )
			return false;

		stream.seekg( 0, std::ios::end );
		const std::streamoff size = stream.tellg();
		stream.seekg( 0, std::ios::beg );

		if ( size <= 0 )
			return false;

		code.resize( static_cast<std::size_t>( size ) );
		stream.read( reinterpret_cast<char *>( code.data() ), size );
		return stream.good();
	}

	bool write_binary_file( const std::string &path, const std::vector<Uint8> &code )
	{
		if ( code.empty() )
			return false;

		std::ofstream stream( path.c_str(), std::ios::binary | std::ios::trunc );
		if ( !stream )
			return false;

		stream.write( reinterpret_cast<const char *>( code.data() ), static_cast<std::streamsize>( code.size() ) );
		return stream.good();
	}

	bool compile_shader_blob_uncached(
		const std::string &source_id,
		const std::string &translated_source,
		bool vertex_stage,
		ShaderBlob &blob, const std::string &root )
	{
		std::string cache_root = root;
		confirm_directory( cache_root, "" );
		confirm_directory( cache_root, "shaders/" );
		cache_root = join_path( cache_root, "shaders/" );
		confirm_directory( cache_root, "sdl3/" );
		cache_root = join_path( cache_root, "sdl3/" );

		std::string shader_name = path_filename( source_id );
		if ( shader_name.empty() )
			shader_name = source_id;

		const std::string cache_name =
			sanitize_filename( shader_name ) + "-" + std::to_string( std::hash<std::string>{}( translated_source ) );
		const std::string stage_name = vertex_stage ? "vert" : "frag";
		const std::string spirv_path = join_path( cache_root, cache_name + "." + stage_name + ".spv" );
		bool compiled = false;
		if ( !file_exists( spirv_path ) || !read_binary_file( spirv_path, blob.code ) || blob.code.empty() )
		{
			std::string diagnostics;
			blob.code.clear();
			compiled = true;

			if ( !fe_glslang_compile_to_spirv( shader_name, translated_source, vertex_stage, blob.code, diagnostics ) || blob.code.empty() )
			{
				FeLog() << "SDL: shader_compile: error " << shader_name << std::endl;
				if ( !diagnostics.empty() )
					FeLog() << "SDL: " << diagnostics << std::endl;
				return false;
			}

			if ( !diagnostics.empty() )
				FeDebug() << "SDL: " << diagnostics << std::endl;

			write_binary_file( spirv_path, blob.code );
		}

		if ( compiled )
			FeDebug() << "SDL: shader_compile: ok " << shader_name << std::endl;

		blob.format = SDL_GPU_SHADERFORMAT_SPIRV;
		blob.entrypoint = "main";
		if ( !vertex_stage )
			blob.black_center_mask = shader_center_proof::classify( blob.code );

		return true;
	}

}

bool compile_shader_blob( const std::string &source_id, const std::string &source,
	bool vertex, ShaderBlob &blob, std::shared_ptr<void> *request, bool *pending )
{
	auto &cache = FeResourceCache::get();
	const std::string key = std::string( vertex ? "vert|" : "frag|" ) + std::to_string( std::hash<std::string>{}( source ) );
	auto entry = request ? std::static_pointer_cast<ShaderCompileCacheEntry>( *request ) : nullptr;
	if ( entry && entry->key != key ) entry.reset();
	if ( !entry ) entry = cache.find<ShaderCompileCacheEntry>( FeResourceCache::Shader, key );
	if ( !entry )
	{
		auto candidate = std::make_shared<ShaderCompileCacheEntry>();
		candidate->key = key;
		entry = std::static_pointer_cast<ShaderCompileCacheEntry>( cache.acquire( FeResourceCache::Shader, key, candidate ) );
	}
	if ( request ) *request = entry;
	if ( !entry->started.exchange( true ) )
	{
		const auto root = get_shader_cache_base_path();
		auto compile = [entry, source_id, source, vertex, root, key]
		{
			try { entry->compile_failed = !compile_shader_blob_uncached( source_id, source, vertex, entry->blob, root ); }
			catch ( const std::exception &error )
			{
				entry->compile_failed = true;
				FeLog() << "Error preparing shader: " << source_id << ": " << error.what() << std::endl;
			}
			{
				std::lock_guard<std::mutex> lock( entry->mutex );
				entry->ready.store( true, std::memory_order_release );
			}
			entry->loaded.notify_all();
			FeResourceCache::get().update( FeResourceCache::Shader, key, entry.get(), entry->blob.code.capacity() + sizeof( ShaderCompileCacheEntry ) );
		};
		if ( request ) cache.submit( std::move( compile ) );
		else compile();
	}
	if ( pending )
	{
		*pending = !entry->ready.load( std::memory_order_acquire );
		if ( *pending ) return false;
	}
	else
	{
		std::unique_lock<std::mutex> lock( entry->mutex );
		entry->loaded.wait( lock, [&]{ return entry->ready.load( std::memory_order_acquire ); } );
	}
	if ( entry->compile_failed ) return false;
	blob = entry->blob;
	return !blob.code.empty();
}
