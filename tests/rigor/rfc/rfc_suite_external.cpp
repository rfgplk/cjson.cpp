//  Copyright (c) 2025- David Lucius Severus
//
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE or copy at
//  http://www.boost.org/LICENSE_1_0.txt

// nst/JSONTestSuite, the field's shared accept/reject corpus, run against cjson.
//
//   y_*  MUST be accepted        n_*  MUST be rejected        i_*  implementation-defined
//
// The corpus lives in benches/corpora/web/jsontestsuite/, which is gitignored and populated by
//   scripts/fetch_corpus.sh --suite
// so this file SKIPS CLEANLY when it is absent -- prints a notice and returns the pass
// sentinel. A fresh clone with no network must not fail the suite.
//
// The i_ cases are tallied and printed, never asserted: they are exactly the cases the
// rfc leaves open (huge magnitudes, lone surrogates in the utf-8 sense, bom handling),
// and cjson's answers to them belong in docs/COMPLIANCE.md rather than in a require().

#include "../../../src/cjson/cjson.hpp"

#include "../tutil.hpp"

#include <snowball/snowball.hpp>

#include <micron/linux/io.hpp>
#include <micron/linux/io/ext.hpp>
#include <micron/types.hpp>
#include <micron/vector.hpp>

namespace
{

const char *k_dir = "benches/corpora/web/jsontestsuite";

bool
starts_with(const char *s, const char *pre) noexcept
{
  for ( usize i = 0; pre[i]; ++i )
    if ( s[i] != pre[i] ) return false;
  return true;
}

bool
ends_with_json(const char *s) noexcept
{
  usize n = 0;
  while ( s[n] ) ++n;
  if ( n < 5 ) return false;
  return s[n - 5] == '.' and s[n - 4] == 'j' and s[n - 3] == 's' and s[n - 2] == 'o' and s[n - 1] == 'n';
}

// "benches/corpora/web/jsontestsuite/" + name, into a caller buffer
void
join(char *out, usize cap, const char *name) noexcept
{
  usize k = 0;
  for ( usize i = 0; k + 1 < cap and k_dir[i]; ++i ) out[k++] = k_dir[i];
  if ( k + 1 < cap ) out[k++] = '/';
  for ( usize i = 0; k + 1 < cap and name[i]; ++i ) out[k++] = name[i];
  out[k] = 0;
}

};      // namespace

int
main()
{
  micron::posix::fd_t dir = micron::posix::opendir(k_dir);
  if ( !dir.open() ) {
    snowball::print("rfc_suite_external: benches/corpora/web/jsontestsuite absent -- skipping.");
    snowball::print("   populate it with:  scripts/fetch_corpus.sh --suite");
    return 1;      // skip is a pass; the house has no sb::skip
  }

  u32 y_total = 0, y_fail = 0;
  u32 n_total = 0, n_fail = 0;
  u32 i_total = 0, i_accept = 0;
  u32 unreadable = 0;

  micron::posix::readdir_ctx ctx{};
  for ( ;; ) {
    auto e = micron::posix::readdir_r(dir, ctx);
    if ( e.type == micron::posix::dt_end ) break;
    if ( !ends_with_json(e.d_name.c_str()) ) continue;

    char path[512];
    join(path, sizeof(path), e.d_name.c_str());
    bool complete = false;
    auto data = tutil::slurp(path, &complete);
    if ( !complete ) {
      snowball::print("could not read ", path);
      ++unreadable;
      continue;
    }

    const auto input = tutil::view(data);
    const auto err = cjson::validate(input);
    const bool accepted = err == cjson::error::ok;
    const bool parsed = cjson::parse(input).is_first();

    // the open cases include numeric ranges where validation and conversion may differ
    if ( starts_with(e.d_name.c_str(), "y_") ) {
      ++y_total;
      if ( !accepted or !parsed ) {
        ++y_fail;
        snowball::print("y_ case REJECTED (must accept): ", e.d_name.c_str());
        snowball::print("   validate ", cjson::error_name(err), " parse ", u32(parsed));
      }
    } else if ( starts_with(e.d_name.c_str(), "n_") ) {
      ++n_total;
      if ( accepted or parsed ) {
        ++n_fail;
        snowball::print("n_ case ACCEPTED (must reject): ", e.d_name.c_str());
      }
    } else if ( starts_with(e.d_name.c_str(), "i_") ) {
      ++i_total;
      if ( accepted ) ++i_accept;
    }
  }
  micron::posix::closedir(dir);

  snowball::print("");
  snowball::print("nst/JSONTestSuite results");
  snowball::print("  y_ (must accept) : ", y_total, "   failures: ", y_fail);
  snowball::print("  n_ (must reject) : ", n_total, "   failures: ", n_fail);
  snowball::print("  i_ (open)        : ", i_total, "   accepted: ", i_accept);
  sb::test_case("all external json files were read in full");
  sb::require(unreadable, u32(0));
  sb::end_test_case();

  {
    sb::test_case("nst/JSONTestSuite: every y_ case is accepted");
    sb::require(y_fail, static_cast<u32>(0));
    sb::end_test_case();
  }
  {
    sb::test_case("nst/JSONTestSuite: every n_ case is rejected");
    sb::require(n_fail, static_cast<u32>(0));
    sb::end_test_case();
  }
  {
    // a corpus that produced no cases means the fetch half-succeeded; that must not read
    // as a pass
    sb::test_case("nst/JSONTestSuite: the corpus actually contained cases");
    sb::require_greater(y_total + n_total + i_total, static_cast<u32>(0));
    sb::end_test_case();
  }
  return 1;
}
