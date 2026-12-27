#pragma once

#include <micron/linux/io.hpp>
#include <micron/linux/io/ext.hpp>
#include <micron/vector.hpp>

namespace corpus_data
{

inline micron::vector<u8>
slurp(const char *path)
{
  micron::vector<u8> out;
  if ( !path ) return out;
  micron::posix::fd_t fd = micron::posix::open_read(path);
  if ( !fd.open() ) return out;
  micron::stat_t st{};
  if ( micron::fstat(fd, st) < 0 or st.st_size <= 0 ) {
    micron::posix::close_fd(fd);
    return out;
  }
  out.reserve(static_cast<usize>(st.st_size) + 1);
  u8 buf[65536];
  for ( ;; ) {
    const max_t n = micron::posix::read(fd, buf, sizeof(buf));
    if ( n <= 0 ) break;
    for ( max_t i = 0; i < n; i++ ) out.push_back(buf[i]);
  }
  micron::posix::close_fd(fd);
  if ( out.size() != usize(st.st_size) ) return {};
  return out;
}

inline bool
streq(const char *a, const char *b) noexcept
{
  if ( a == nullptr or b == nullptr ) return false;
  while ( *a and *a == *b ) {
    ++a;
    ++b;
  }
  return *a == *b;
}

inline constexpr const char *cases[] = { "64kb", "128KB", "256KB", "512KB", "twitter", "1MB", "5MB", "large" };

inline const char *
corpus_path(const char *name) noexcept
{
  if ( streq(name, "canada") ) return "benches/corpora/web/canada.json";
  if ( streq(name, "countries.geo") ) return "benches/corpora/web/countries.geo.json";
  if ( streq(name, "64kb") ) return "benches/corpora/64kb.json";
  if ( streq(name, "128KB") ) return "benches/corpora/128KB.json";
  if ( streq(name, "256KB") ) return "benches/corpora/256KB.json";
  if ( streq(name, "1MB") ) return "benches/corpora/1MB.json";
  if ( streq(name, "5MB") ) return "benches/corpora/5MB.json";
  if ( streq(name, "large") or streq(name, "large-file") ) return "benches/corpora/large-file.json";
  if ( streq(name, "512KB") ) return "benches/corpora/512KB.json";
  if ( streq(name, "twitter") ) return "benches/corpora/twitter.json";
  return nullptr;
}

}      // namespace corpus_data
