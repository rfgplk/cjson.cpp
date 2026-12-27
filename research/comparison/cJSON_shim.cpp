#include <cJSON.h>

extern "C" int
cjson_c_parse(void *, const char *buf, unsigned long n)
{
  cJSON *doc = cJSON_ParseWithLengthOpts(buf, n + 1, nullptr, 1);
  if ( !doc ) return 0;
  cJSON_Delete(doc);
  return 1;
}
