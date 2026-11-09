/* mDNS / DNS-SD packets and rules (connect/mdns.hpp); no I/O here. */
#include "connect/mdns.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>

namespace web::mdns {
namespace {

constexpr uint16_t kClassIn = 1;
constexpr uint16_t kTopBit = 0x8000; /* QU in questions, cache-flush in records */

std::string lower(std::string s) {
  for (char &c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

struct Reader {
  const uint8_t *p;
  size_t n, at = 0;
  bool ok = true;

  uint16_t u16() {
    if (at + 2 > n) { ok = false; return 0; }
    const uint16_t v = static_cast<uint16_t>(p[at] << 8 | p[at + 1]);
    at += 2;
    return v;
  }
  uint32_t u32() {
    const uint32_t hi = u16();
    return hi << 16 | u16();
  }
  /* A name at @pos; pointers must point backwards, so loops end. */
  std::string name_at(size_t pos, size_t *end) {
    std::string out;
    bool jumped = false;
    for (;;) {
      if (pos >= n) { ok = false; return {}; }
      const uint8_t len = p[pos];
      if ((len & 0xC0) == 0xC0) {
        if (pos + 1 >= n) { ok = false; return {}; }
        const size_t to = static_cast<size_t>(len & 0x3F) << 8 | p[pos + 1];
        if (!jumped && end)
          *end = pos + 2;
        if (to >= pos) { ok = false; return {}; }
        jumped = true;
        pos = to;
        continue;
      }
      if (len & 0xC0) { ok = false; return {}; }
      if (len == 0) {
        if (!jumped && end)
          *end = pos + 1;
        return out;
      }
      if (pos + 1 + len > n || out.size() + len + 1 > 255) { ok = false; return {}; }
      if (!out.empty())
        out += '.';
      out.append(reinterpret_cast<const char *>(p + pos + 1), len);
      pos += 1 + len;
    }
  }
  std::string name() {
    size_t end = at;
    std::string s = name_at(at, &end);
    at = end;
    return s;
  }
};

bool read_record(Reader &r, Record &rec, bool &keep) {
  rec.name = r.name();
  rec.type = r.u16();
  const uint16_t cls = r.u16();
  rec.ttl = r.u32();
  const uint16_t len = r.u16();
  if (!r.ok || r.at + len > r.n)
    return false;
  const size_t end = r.at + len;
  rec.flush = cls & kTopBit;
  keep = (cls & ~kTopBit) == kClassIn;
  Reader in{r.p, end, r.at}; /* rdata must not reach past its length */
  if (rec.type == kTypeA && len == 4) {
    rec.ip = in.u32();
  } else if (rec.type == kTypePtr) {
    rec.target = in.name();
  } else if (rec.type == kTypeSrv) {
    in.u16(); /* priority */
    in.u16(); /* weight */
    rec.port = in.u16();
    rec.target = in.name();
  } else if (rec.type == kTypeTxt) {
    while (in.at < end) {
      const uint8_t l = r.p[in.at++];
      if (in.at + l > end) { in.ok = false; break; }
      if (l)
        rec.txt.emplace_back(reinterpret_cast<const char *>(r.p + in.at), l);
      in.at += l;
    }
  }
  r.at = end;
  return in.ok;
}

struct Writer {
  std::string out;
  std::map<std::string, size_t> names; /* lower-cased suffix -> offset */

  void u16(uint16_t v) {
    out += static_cast<char>(v >> 8);
    out += static_cast<char>(v & 0xff);
  }
  void u32(uint32_t v) {
    u16(static_cast<uint16_t>(v >> 16));
    u16(static_cast<uint16_t>(v));
  }
  void name(const std::string &dotted, bool compress = true) {
    size_t pos = 0;
    while (pos < dotted.size()) {
      const std::string rest = lower(dotted.substr(pos));
      const auto hit = names.find(rest);
      if (compress && hit != names.end()) {
        u16(static_cast<uint16_t>(0xC000 | hit->second));
        return;
      }
      if (compress && out.size() < 0x3FFF)
        names.emplace(rest, out.size());
      size_t dot = dotted.find('.', pos);
      if (dot == std::string::npos)
        dot = dotted.size();
      const size_t len = std::min<size_t>(dot - pos, 63);
      out += static_cast<char>(len);
      out.append(dotted, pos, len);
      pos = dot + 1;
    }
    out += '\0';
  }
};

void write_rdata(Writer &w, const Record &rec, bool compress) {
  const size_t len_at = w.out.size();
  w.u16(0);
  switch (rec.type) {
  case kTypeA:
    w.u32(rec.ip);
    break;
  case kTypePtr:
    w.name(rec.target, compress);
    break;
  case kTypeSrv:
    w.u16(0);
    w.u16(0);
    w.u16(rec.port);
    w.name(rec.target, false); /* RFC 6762 §18.14: no compression in SRV */
    break;
  case kTypeTxt:
    if (rec.txt.empty())
      w.out += '\0';
    for (const std::string &s : rec.txt) {
      const size_t l = std::min<size_t>(s.size(), 255);
      w.out += static_cast<char>(l);
      w.out.append(s, 0, l);
    }
    break;
  default:
    break;
  }
  const size_t len = w.out.size() - len_at - 2;
  w.out[len_at] = static_cast<char>(len >> 8);
  w.out[len_at + 1] = static_cast<char>(len & 0xff);
}

void write_record(Writer &w, const Record &rec) {
  w.name(rec.name);
  w.u16(rec.type);
  w.u16(static_cast<uint16_t>(kClassIn | (rec.flush ? kTopBit : 0)));
  w.u32(rec.ttl);
  write_rdata(w, rec, true);
}

/* Uncompressed rdata, lower-cased names: compared byte-wise for conflicts. */
std::string rdata(const Record &rec) {
  Record r = rec;
  r.target = lower(r.target);
  Writer w;
  write_rdata(w, r, false);
  return w.out.substr(2);
}

bool same_record(const Record &a, const Record &b) {
  return a.type == b.type && same_name(a.name, b.name) && rdata(a) == rdata(b);
}

bool ends_with_name(const std::string &name, const std::string &suffix) {
  return name.size() > suffix.size() + 1 && name[name.size() - suffix.size() - 1] == '.' &&
         same_name(name.substr(name.size() - suffix.size()), suffix);
}

} // namespace

bool same_name(const std::string &a, const std::string &b) {
  return a.size() == b.size() && lower(a) == lower(b);
}

std::string txt_value(const std::vector<std::string> &txt, const char *key) {
  const size_t k = std::strlen(key);
  for (const std::string &s : txt)
    if (s.size() > k && s[k] == '=' && same_name(s.substr(0, k), key))
      return s.substr(k + 1);
  return {};
}

bool parse(const uint8_t *data, size_t size, Message &out) {
  out = Message{};
  Reader r{data, size};
  out.id = r.u16();
  const uint16_t flags = r.u16();
  const uint16_t counts[4] = {r.u16(), r.u16(), r.u16(), r.u16()};
  if (!r.ok || (flags & 0x7800) != 0) /* only standard queries */
    return false;
  out.response = flags & 0x8000;
  for (uint16_t i = 0; i < counts[0]; ++i) {
    Question q;
    q.name = r.name();
    q.type = r.u16();
    const uint16_t cls = r.u16();
    q.unicast = cls & kTopBit;
    if (!r.ok)
      return false;
    if ((cls & ~kTopBit) == kClassIn || (cls & ~kTopBit) == 255)
      out.questions.push_back(q);
  }
  std::vector<Record> *sections[3] = {&out.answers, &out.authority, &out.additional};
  for (int s = 0; s < 3; ++s)
    for (uint16_t i = 0; i < counts[s + 1]; ++i) {
      Record rec;
      bool keep = false;
      if (!read_record(r, rec, keep))
        return false;
      if (keep)
        sections[s]->push_back(std::move(rec));
    }
  return true;
}

std::string build(const Message &msg) {
  Writer w;
  w.u16(msg.id);
  w.u16(msg.response ? 0x8400 : 0); /* response + authoritative */
  w.u16(static_cast<uint16_t>(msg.questions.size()));
  w.u16(static_cast<uint16_t>(msg.answers.size()));
  w.u16(static_cast<uint16_t>(msg.authority.size()));
  w.u16(static_cast<uint16_t>(msg.additional.size()));
  for (const Question &q : msg.questions) {
    w.name(q.name);
    w.u16(q.type);
    w.u16(static_cast<uint16_t>(kClassIn | (q.unicast ? kTopBit : 0)));
  }
  for (const auto *section : {&msg.answers, &msg.authority, &msg.additional})
    for (const Record &rec : *section)
      write_record(w, rec);
  return w.out;
}

bool valid_host(const std::string &host) {
  if (host.empty() || host.size() > kMaxHost || host.front() == '-' || host.back() == '-')
    return false;
  return std::all_of(host.begin(), host.end(), [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-';
  });
}

std::string pick_host(const std::string &setting, const std::string &console_name,
                      const std::string &id) {
  if (valid_host(setting))
    return lower(setting);
  std::string slug;
  for (char c : lower(console_name)) {
    if (c == '\'')
      continue; /* "Alex's" -> "alexs" */
    if (std::isalnum(static_cast<unsigned char>(c)) && !(c & 0x80))
      slug += c;
    else if (!slug.empty() && slug.back() != '-')
      slug += '-';
  }
  if (slug.rfind("ps5-", 0) != 0)
    slug = "ps5-" + slug;
  slug.resize(std::min(slug.size(), kMaxHost));
  while (!slug.empty() && slug.back() == '-')
    slug.pop_back();
  if (slug.size() > 4 && valid_host(slug))
    return slug;
  return "ps5-" + lower(id.substr(0, 4));
}

std::string next_host(const std::string &host) {
  unsigned n = 1;
  std::string base = host;
  const size_t dash = host.rfind('-');
  if (dash != std::string::npos && dash + 1 < host.size() &&
      std::all_of(host.begin() + dash + 1, host.end(),
                  [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }) &&
      host.size() - dash <= 4) {
    n = static_cast<unsigned>(std::stoul(host.substr(dash + 1)));
    base = host.substr(0, dash);
  }
  const std::string suffix = "-" + std::to_string(n + 1);
  base.resize(std::min(base.size(), kMaxHost - suffix.size()));
  while (!base.empty() && base.back() == '-')
    base.pop_back();
  return base + suffix;
}

std::vector<Record> own_records(const Self &self, uint32_t ttl) {
  const std::string host = self.host + ".local";
  const std::string instance = self.host + "." + kService;
  std::vector<Record> out(5);
  out[0].name = host, out[0].type = kTypeA, out[0].ip = self.ip;
  out[1].name = instance, out[1].type = kTypeSrv, out[1].port = self.port, out[1].target = host;
  out[2].name = instance, out[2].type = kTypeTxt, out[2].txt = self.txt;
  out[3].name = kService, out[3].type = kTypePtr, out[3].target = instance;
  out[4].name = kServices, out[4].type = kTypePtr, out[4].target = kService;
  for (size_t i = 0; i < out.size(); ++i) {
    out[i].ttl = ttl;
    out[i].flush = i < 3; /* PTRs are shared, the rest is ours alone */
  }
  return out;
}

Answer answer(const Message &query, const std::vector<Record> &own) {
  Answer a;
  if (query.response)
    return a;
  bool any = false, all_unicast = true;
  const auto known = [&](const Record &rec) {
    for (const Record &k : query.answers)
      if (same_record(k, rec) && k.ttl >= rec.ttl / 2)
        return true;
    return false;
  };
  const auto add = [](std::vector<size_t> &v, size_t i) {
    if (std::find(v.begin(), v.end(), i) == v.end())
      v.push_back(i);
  };
  for (const Question &q : query.questions)
    for (size_t i = 0; i < own.size(); ++i) {
      if (!same_name(q.name, own[i].name) || (q.type != kTypeAny && q.type != own[i].type))
        continue;
      any = true;
      all_unicast = all_unicast && q.unicast;
      if (!known(own[i]))
        add(a.answers, i);
    }
  if (own.size() == 5)
    for (size_t i : std::vector<size_t>(a.answers)) {
      if (i == 3) { /* PTR service -> SRV, TXT, A */
        add(a.additional, 1);
        add(a.additional, 2);
        add(a.additional, 0);
      } else if (i == 1) { /* SRV -> A */
        add(a.additional, 0);
      }
    }
  std::erase_if(a.additional, [&](size_t i) {
    return std::find(a.answers.begin(), a.answers.end(), i) != a.answers.end() || known(own[i]);
  });
  a.unicast = any && all_unicast;
  return a;
}

Message make_reply(const Message &query, const std::vector<Record> &own, const Answer &a,
                   bool legacy) {
  Message m;
  m.response = true;
  const auto take = [&](size_t i) {
    Record r = own[i];
    if (legacy) {
      r.ttl = std::min<uint32_t>(r.ttl, 10);
      r.flush = false;
    }
    return r;
  };
  for (size_t i : a.answers)
    m.answers.push_back(take(i));
  for (size_t i : a.additional)
    m.additional.push_back(take(i));
  if (legacy) {
    m.id = query.id;
    m.questions = query.questions;
    for (Question &q : m.questions)
      q.unicast = false;
  }
  return m;
}

bool conflicts(const Message &msg, const std::vector<Record> &own, bool probing) {
  /* our unique records: A, SRV, TXT */
  const auto clash = [&](const Record &theirs, bool by_order) {
    for (size_t i = 0; i < own.size() && i < 3; ++i) {
      const Record &mine = own[i];
      if (!same_name(theirs.name, mine.name))
        continue;
      if (by_order) { /* simultaneous probes: the later data wins (§8.2) */
        if (theirs.type == mine.type && rdata(theirs) > rdata(mine))
          return true;
      } else if (theirs.type == mine.type && rdata(theirs) != rdata(mine)) {
        return true;
      }
    }
    return false;
  };
  if (msg.response) {
    for (const auto *section : {&msg.answers, &msg.additional})
      for (const Record &rec : *section)
        if (clash(rec, false))
          return true;
    return false;
  }
  if (probing)
    for (const Record &rec : msg.authority)
      if (clash(rec, true))
        return true;
  return false;
}

Message probe(const std::vector<Record> &own) {
  Message m;
  /* QM, not QU: a unicast defence to port 5353 may reach the system's own
     responder instead of us (the port is shared), a multicast one reaches both */
  for (size_t i : {size_t(0), size_t(1)})
    m.questions.push_back({own[i].name, kTypeAny, false});
  for (size_t i = 0; i < 3; ++i) {
    m.authority.push_back(own[i]);
    m.authority.back().flush = false;
  }
  return m;
}

Message browse() {
  Message m;
  m.questions.push_back({kService, kTypePtr, false});
  return m;
}

std::vector<Peer> peers_in(const Message &msg) {
  std::vector<Peer> out;
  if (!msg.response)
    return out;
  std::vector<const Record *> all;
  for (const auto *section : {&msg.answers, &msg.additional})
    for (const Record &rec : *section)
      all.push_back(&rec);
  const auto find = [&](const std::string &name, uint16_t type) -> const Record * {
    for (const Record *r : all)
      if (r->type == type && same_name(r->name, name))
        return r;
    return nullptr;
  };
  for (const Record *srv : all) {
    if (srv->type != kTypeSrv || !ends_with_name(srv->name, kService))
      continue;
    const Record *txt = find(srv->name, kTypeTxt);
    const Record *a = find(srv->target, kTypeA);
    Peer p;
    p.instance = srv->name.substr(0, srv->name.size() - std::strlen(kService) - 1);
    p.ttl = srv->ttl;
    if (p.ttl && (!txt || !a))
      continue;
    if (txt) {
      p.id = txt_value(txt->txt, "id");
      p.name = txt_value(txt->txt, "name");
      p.model = txt_value(txt->txt, "model");
      p.fw = txt_value(txt->txt, "fw");
      p.ver = txt_value(txt->txt, "ver");
      p.pin = txt_value(txt->txt, "pin") == "1";
    }
    if (a)
      p.ip = a->ip;
    p.port = srv->port;
    const std::string &t = srv->target;
    p.host = t.size() > 6 && same_name(t.substr(t.size() - 6), ".local") ? t.substr(0, t.size() - 6) : t;
    if (p.ttl && p.id.empty())
      continue;
    out.push_back(std::move(p));
  }
  /* PTR goodbyes without an SRV */
  for (const Record *ptr : all)
    if (ptr->type == kTypePtr && ptr->ttl == 0 && same_name(ptr->name, kService) &&
        ends_with_name(ptr->target, kService) && !find(ptr->target, kTypeSrv)) {
      Peer p;
      p.instance = ptr->target.substr(0, ptr->target.size() - std::strlen(kService) - 1);
      out.push_back(std::move(p));
    }
  return out;
}

} // namespace web::mdns
