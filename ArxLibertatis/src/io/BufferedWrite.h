// Explicitly coalesce small archive writes. Do not rely on the platform filebuf honoring pubsetbuf().
#ifndef ARX_IO_BUFFEREDWRITE_H
#define ARX_IO_BUFFEREDWRITE_H
#include <algorithm>
#include <cstring>
#include <ostream>
#include <streambuf>
namespace io {
class BufferedWriteStream final : public std::ostream {
	class Buffer final : public std::streambuf {
		std::ostream & m_sink;
		std::streamoff m_written = 0;
		void (*m_onWrite)();
		bool drain() {
			const auto count = pptr() - pbase();
			if(!count) return true;
			m_sink.write(pbase(), count);
			if(m_onWrite) m_onWrite();
			if(!m_sink) return false;
			m_written += count;
			setp(pbase(), epptr());
			return true;
		}
		std::streamsize xsputn(const char * data, std::streamsize size) override {
			std::streamsize done = 0;
			while(done < size) {
				if(pptr() == epptr() && !drain()) break;
				auto count = std::min<std::streamsize>(size - done, epptr() - pptr());
				std::memcpy(pptr(), data + done, size_t(count));
				pbump(int(count));
				done += count;
			}
			return done;
		}
		int_type overflow(int_type ch) override {
			if(!drain()) return traits_type::eof();
			if(!traits_type::eq_int_type(ch, traits_type::eof())) {
				*pptr() = traits_type::to_char_type(ch);
				pbump(1);
			}
			return traits_type::not_eof(ch);
		}
		int sync() override {
			if(!drain()) return -1;
			m_sink.flush();
			return m_sink ? 0 : -1;
		}
		pos_type seekoff(off_type offset, std::ios_base::seekdir direction, std::ios_base::openmode mode) override {
			if(offset == 0 && direction == std::ios_base::cur && (mode & std::ios_base::out)) {
				return pos_type(m_written + (pptr() - pbase()));
			}
			return pos_type(off_type(-1));
		}
	public:
		Buffer(std::ostream & sink, char * data, size_t size, void (*onWrite)())
			: m_sink(sink), m_onWrite(onWrite) { setp(data, data + size); }
	};
	Buffer m_buffer;
public:
	BufferedWriteStream(std::ostream & sink, char * data, size_t size, void (*onWrite)() = nullptr)
		: std::ostream(nullptr), m_buffer(sink, data, size, onWrite) { rdbuf(&m_buffer); }
	// Explicit flush is required; aborting a transaction deliberately discards buffered bytes.
};
}
#endif
