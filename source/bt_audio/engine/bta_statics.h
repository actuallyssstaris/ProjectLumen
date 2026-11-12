/* Force-included into every engine source (CMake -include): all of the
 * engine's writable statics land in two sections of their own, so the
 * service can give a new run the state a new process would have
 * (glue/service.cpp, fresh_statics). The engine was written to run once per
 * process; the Toolbox switch starts it again in the same one. */
#pragma clang section bss = "bta_bss" data = "bta_data"
