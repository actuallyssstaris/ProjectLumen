#pragma once

#include <string>

/* x5Guard diagnostics: every dynamic resolve the ShellUI module makes (a
   managed image, class, method, field, property or enum member, a detour, a
   native symbol, a byte pattern, a shape a page script looks for, a file) is
   noted here. A miss is logged at once with its component, what was looked
   for and the evidence of how far the lookup got; hits are counted. A
   report (/data/AniketosHEN/x5guard_diag.json) lists every component with
   its hits and misses, the firmware and the console model, so a log or a
   sent report tells which lookup broke on which firmware. Nothing here may
   ever crash or block the caller: notes are cheap, bounded and thread-safe.

   Fixed interface for the agents building it; implementation: diag.cpp. */
namespace X5Guard::Diag {

enum class Kind {
  Image,    /* a managed assembly image (getDLLimage, LoadedImage) */
  Class,    /* mono_class_from_name, NestedClass */
  Method,   /* a managed method (Get_Address_of_Method, MethodOf) */
  Field,    /* a managed field or property */
  Enum,     /* an enum member read by name */
  Detour,   /* InstallDetour */
  Symbol,   /* a native symbol (dlsym, NID) */
  Pattern,  /* a byte-shape scan in native code */
  Script,   /* a shape a page (RN) script looks for */
  File,     /* a file or folder the feature needs */
  Other,
};

/* The component everything noted on this thread belongs to while the scope
   lives ("OSK", "PadSpeaker", "PsnShield", ...). Nested scopes restore the
   outer one. */
class Scope {
public:
  explicit Scope(const char *component);
  ~Scope();
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;

private:
  const char *previous_;
};

/* A lookup tried first with a fallback after it (Boot/3 before Boot/2): a
   miss while a probe lives is neither counted nor logged; the fallback's
   own result is what counts. */
class Probe {
public:
  Probe();
  ~Probe();
  Probe(const Probe &) = delete;
  Probe &operator=(const Probe &) = delete;
};

/* The component of the current scope, or "unscoped". */
const char *Component();

/* One resolve attempt. `what` names the target ("Sce.Vsh.UILib.dll",
   "Sce.Vsh.ErrorDialog.PropertyGenerator.OpenLink/2", "libSceAudioOut:
   capture"), `detail` the evidence on a miss ("string found, lea found, no
   prologue within 0x400"). `component` overrides the scope's. Returns `ok`
   so a caller can write `if (!Note(..., x != nullptr, ...)) return;`. */
bool Note(Kind kind, const char *what, bool ok,
          const std::string &detail = std::string(),
          const char *component = nullptr);

/* A feature that turned itself off (fail soft): logged prominently and
   listed in the report with its reason. */
void FeatureOff(const char *component, const std::string &reason);

/* The report written now (also done by itself a while after start and
   whenever new misses arrive); returns its path, or empty. */
std::string WriteReport();

/* For the Toolbox: hits and misses so far, and the components with a miss. */
unsigned Hits();
unsigned Misses();
std::string MissingComponents(); /* "OSK, PadSpeaker" or empty */

} // namespace X5Guard::Diag
