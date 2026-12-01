// Lookup entries that only name declarations owned by imported modules are
// not written into the lookup tables of the translation unit and namespaces
// with a single key declaration. Check that lookups still find everything
// through the tables of the owning modules, also for a namespace that was
// declared independently in several modules.
//
// RUN: rm -rf %t
// RUN: split-file %s %t
// RUN: %clang_cc1 -std=c++17 -fmodules -fimplicit-module-maps \
// RUN:   -fmodules-cache-path=%t/cache -I%t %t/use.cpp -verify
// RUN: %clang_cc1 -std=c++17 -fmodules -fimplicit-module-maps \
// RUN:   -fmodules-cache-path=%t/cache -I%t %t/use.cpp -verify
// RUN: llvm-bcanalyzer --dump --show-binary-blobs %t/cache/*/B-*.pcm \
// RUN:   | FileCheck %s --check-prefix=B

//--- module.modulemap
module A1 { header "a1.h" export * }
module A2 { header "a2.h" export * }
module B { header "b.h" export * }
module C { header "c.h" export * }

//--- a1.h
namespace N { struct S {}; inline int f(S) { return 1; } }
namespace M { inline int g(int) { return 1; } }
inline int top1() { return 1; }

//--- a2.h
namespace N { struct T {}; inline int f(T) { return 2; } }
inline int top2() { return 2; }

//--- b.h
#include "a1.h"
#include "a2.h"
// Look up imported names, so that they end up in B's lookup maps.
inline int b() {
  return top1() + top2() + N::f(N::S()) + N::f(N::T()) + M::g(0);
}

//--- c.h
#include "b.h"
namespace N { inline int h() { return 3; } }
inline int c() { return f(N::S()) + f(N::T()) + N::h() + M::g(1); }

//--- use.cpp
// expected-no-diagnostics
#include "c.h"
int use() {
  N::S s; N::T t;
  return top1() + top2() + b() + c() + f(s) + f(t) + N::f(s) + N::f(t) +
         N::h() + M::g(2) + ::N::h();
}
template <class X> int adl(X x) { return f(x); }
int use2() { return adl(N::S()) + adl(N::T()); }

// B.pcm records UPDATE_VISIBLE for the TU, N and M.
// B: <UPDATE_VISIBLE
