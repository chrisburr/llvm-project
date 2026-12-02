// Test -fmodules-skip-unreferenced-implicit-instantiations: implicit
// instantiations that nothing else in a module file refers to are not
// written, and importers instantiate them again when they need them.
//
// RUN: rm -rf %t
// RUN: split-file %s %t
// RUN: cd %t
//
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules -x c++ \
// RUN:   -fmodule-name=A -emit-module module.modulemap -o A-all.pcm
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules -x c++ \
// RUN:   -fmodule-name=B -emit-module module.modulemap -o B-all.pcm \
// RUN:   -fmodule-file=A-all.pcm
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules -x c++ \
// RUN:   -fmodules-skip-unreferenced-implicit-instantiations \
// RUN:   -fmodule-name=A -emit-module module.modulemap -o A.pcm
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules -x c++ \
// RUN:   -fmodules-skip-unreferenced-implicit-instantiations \
// RUN:   -fmodule-name=B -emit-module module.modulemap -o B.pcm \
// RUN:   -fmodule-file=A.pcm
//
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules \
// RUN:   -fmodule-map-file=module.modulemap -fmodule-file=A-all.pcm \
// RUN:   -fmodule-file=B-all.pcm -ast-dump-all -ast-dump-filter Tmpl dump.cpp \
// RUN:   | FileCheck dump.cpp --check-prefixes=CHECK,ALL
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules \
// RUN:   -fmodule-map-file=module.modulemap -fmodule-file=A.pcm \
// RUN:   -fmodule-file=B.pcm -ast-dump-all -ast-dump-filter Tmpl dump.cpp \
// RUN:   | FileCheck dump.cpp --check-prefixes=CHECK,SKIP
//
// The importer gets the same results with both sets of module files.
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules \
// RUN:   -fmodule-map-file=module.modulemap -fmodule-file=A-all.pcm \
// RUN:   -fmodule-file=B-all.pcm -verify use.cpp
// RUN: %clang_cc1 -std=c++20 -fmodules -fno-implicit-modules \
// RUN:   -fmodule-map-file=module.modulemap -fmodule-file=A.pcm \
// RUN:   -fmodule-file=B.pcm -verify use.cpp
//
// The option has no effect on a PCH.
// RUN: %clang_cc1 -std=c++20 -x c++-header -emit-pch a.h -o all.pch
// RUN: %clang_cc1 -std=c++20 -x c++-header -emit-pch a.h -o skip.pch \
// RUN:   -fmodules-skip-unreferenced-implicit-instantiations
// RUN: cmp all.pch skip.pch

//--- module.modulemap
module A { header "a.h" export * }
module B { header "b.h" export * }

//--- a.h
template <typename T> struct ClassTmpl { T t; };
template <typename T> struct ClassTmpl<T *> { T *p; };
template <typename T> constexpr int VarTmpl = sizeof(T);

// Only the signatures of the losing candidates of the calls below refer to
// TraitTmpl<T> and VarTmpl<T>.
template <typename T> struct TraitTmpl { using type = long; };
template <typename T> constexpr int FuncTmpl(T, int) { return 1; }
template <typename T>
constexpr int FuncTmpl(T, typename TraitTmpl<T>::type,
                       int (*)[VarTmpl<T>] = nullptr) {
  return 2;
}

constexpr int useA() {
  ClassTmpl<char> c{};  // referenced
  ClassTmpl<int *> p{}; // referenced, instantiated from a partial specialization
  return FuncTmpl(c.t, 0) + VarTmpl<short> + (p.p ? 1 : 0);
}

template <> struct ClassTmpl<bool> { int b; }; // explicit specialization
template struct ClassTmpl<long>;               // explicit instantiation
extern template struct ClassTmpl<double>;      // explicit instantiation decl

// Referenced from the written static_assert.
static_assert(sizeof(ClassTmpl<unsigned>) == sizeof(unsigned));

//--- b.h
#include "a.h"
// Instantiations of templates from another module.
constexpr int useB() {
  ClassTmpl<short> s{}; // referenced
  return s.t + FuncTmpl(s.t, 0);
}

//--- dump.cpp
#include "b.h"

// The instantiations that are written are found through their template.
// CHECK-LABEL: Dumping ClassTmpl:
// CHECK-NEXT:  ClassTemplateDecl {{.*}} ClassTmpl
// CHECK:       ClassTemplateSpecializationDecl {{.*}} imported in A {{.*}} implicit_instantiation
// CHECK:       TemplateArgument type 'unsigned int'
// CHECK:       ClassTemplateSpecializationDecl {{.*}} imported in A {{.*}} implicit_instantiation
// CHECK:       TemplateArgument type 'char'
// CHECK:       ClassTemplateSpecializationDecl {{.*}} imported in A {{.*}} implicit_instantiation
// CHECK:       TemplateArgument type 'int *'
// CHECK:       ClassTemplateSpecializationDecl {{.*}} imported in B {{.*}} implicit_instantiation
// CHECK:       TemplateArgument type 'short'

// CHECK-LABEL: Dumping VarTmpl:
// CHECK-NEXT:  VarTemplateDecl {{.*}} VarTmpl
// ALL:         TemplateArgument type 'char'
// SKIP-NOT:    TemplateArgument type 'char'
// CHECK:       VarTemplateSpecializationDecl {{.*}} imported in A {{.*}} VarTmpl
// CHECK:       TemplateArgument type 'short'

// CHECK-LABEL: Dumping TraitTmpl:
// CHECK-NEXT:  ClassTemplateDecl {{.*}} TraitTmpl
// ALL:         ClassTemplateSpecializationDecl {{.*}} imported in A {{.*}} TraitTmpl
// ALL:         TemplateArgument type 'char'
// ALL:         ClassTemplateSpecializationDecl {{.*}} imported in B {{.*}} TraitTmpl
// ALL:         TemplateArgument type 'short'
// SKIP-NOT:    ClassTemplateSpecializationDecl

// CHECK-LABEL: Dumping FuncTmpl:
// CHECK-NEXT:  FunctionTemplateDecl {{.*}} FuncTmpl
// CHECK:       FunctionDecl {{.*}} imported in A {{.*}} FuncTmpl 'int (char, int)'
// CHECK:       FunctionDecl {{.*}} imported in B {{.*}} FuncTmpl 'int (short, int)'
// CHECK-LABEL: Dumping FuncTmpl:
// CHECK-NEXT:  FunctionTemplateDecl {{.*}} FuncTmpl
// CHECK:       FunctionDecl {{.*}} FuncTmpl 'int (T, typename TraitTmpl<T>::type, int (*)[VarTmpl<T>])'
// ALL:         FunctionDecl {{.*}} imported in A {{.*}} FuncTmpl 'int (char,
// ALL:         FunctionDecl {{.*}} imported in B {{.*}} FuncTmpl 'int (short,
// SKIP-NOT:    FunctionDecl

// Explicit specializations and instantiations are always written.
// CHECK-LABEL: Dumping ClassTmpl:
// CHECK-NEXT:  ClassTemplateSpecializationDecl {{.*}} explicit_specialization
// CHECK:       TemplateArgument type 'bool'
// CHECK-LABEL: Dumping ClassTmpl:
// CHECK-NEXT:  ClassTemplateSpecializationDecl {{.*}} explicit_instantiation_definition
// CHECK:       TemplateArgument type 'long'
// CHECK-LABEL: Dumping ClassTmpl:
// CHECK-NEXT:  ClassTemplateSpecializationDecl {{.*}} explicit_instantiation_declaration
// CHECK:       TemplateArgument type 'double'

//--- use.cpp
// expected-no-diagnostics
#include "b.h"
static_assert(useA() == 1 + 2 + 0);
static_assert(useB() == 1);
static_assert(VarTmpl<char> == 1);
static_assert(FuncTmpl('a', 0L) == 2);
static_assert(FuncTmpl(short(), 0L) == 2);
ClassTmpl<long> l;
ClassTmpl<bool> b{.b = 1};
ClassTmpl<int *> p{nullptr};
