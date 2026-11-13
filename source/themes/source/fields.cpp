/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* Themes: the field catalog (fields.def) as a table. */
#include "aniketos_themes/ztheme.hpp"

namespace AkThemes {

const std::vector<Field> &Fields() {
  static const std::vector<Field> fields = {
#define ZT_FIELD(key, type, stock, group, mn, mx, flags, asset, choices)        \
  Field{#key, Type::type, stock, group, double(mn), double(mx), uint32_t(flags), \
        Asset::asset, choices},
#include "fields.def"
#undef ZT_FIELD
  };
  return fields;
}

const Field *FindField(std::string_view key) {
  for (const Field &field : Fields())
    if (key == field.key)
      return &field;
  return nullptr;
}

} // namespace AkThemes
