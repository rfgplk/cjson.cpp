#include <json/json.h>

#include <memory>

namespace
{
struct state {
  Json::CharReaderBuilder options;
  std::unique_ptr<Json::CharReader> reader;

  state()
  {
    Json::CharReaderBuilder::strictMode(&options.settings_);
    options["collectComments"] = false;
    reader.reset(options.newCharReader());
  }
};
}      // namespace

extern "C" {
void *
jc_new()
{
  return new state;
}

void
jc_free(void *p)
{
  delete static_cast<state *>(p);
}

int
jc_parse(void *p, const char *buf, unsigned long n)
{
  Json::Value doc;
  return static_cast<state *>(p)->reader->parse(buf, buf + n, &doc, nullptr);
}
}
