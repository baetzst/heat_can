#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <map>
#include "decoder.h"
// Reads lines "pkidhex b0 b1 ... b7" from stdin, prints final "topic<TAB>value" per topic.
static std::map<std::string, std::string> vals, cfgs;
static bool pubf(const char* t, const char* p, bool) {
  std::string ts = t;
  if (ts.find("/config") != std::string::npos) cfgs[ts] = p; else vals[ts] = p;
  return true;
}
int main(int argc, char** argv) {
  DecoderConfig c = {};
  c.decode = true; c.ha = true; c.prefix = "/heizung/burner/"; c.haPrefix = "homeassistant";
  c.hostname = "logamatic"; c.version = "test"; c.chipId = 0xabcdef;
  c.availTopic = "/heizung/burner/status/connection"; c.inEn[0] = c.outEn[0] = true; c.inTopic[0] = "i1"; c.outStateTopic[0] = "o1"; c.outCmdTopic[0] = "c1";
  c.publish = pubf;
  decoderInit(c);
  decoderRepublish();
  char line[256];
  while (fgets(line, sizeof line, stdin)) {
    unsigned id; unsigned b[8];
    if (sscanf(line, "%x %x %x %x %x %x %x %x %x", &id, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]) != 9) continue;
    uint8_t d[8]; for (int i = 0; i < 8; i++) d[i] = b[i];
    decoderFeed(id, false, d, 8);
  }
  bool showcfg = argc > 1;
  for (auto& kv : vals) printf("%s\t%s\n", kv.first.c_str(), kv.second.c_str());
  if (showcfg) for (auto& kv : cfgs) printf("CFG %s\t%s\n", kv.first.c_str(), kv.second.c_str());
}
