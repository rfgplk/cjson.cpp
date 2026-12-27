#include <parson.h>

extern "C" int
parson_parse(void *, const char *buf, unsigned long)
{
  // the fixture provides a trailing nul outside the measured length
  JSON_Value *doc = json_parse_string(buf);
  if ( !doc ) return 0;
  json_value_free(doc);
  return 1;
}
