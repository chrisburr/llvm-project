//===- unittests/Serialization/SerializationRootTest.cpp ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// With -fmodules-skip-unreferenced-implicit-instantiations, an implicit
// instantiation that nothing refers to is only written to a module file if
// the client asks for it through ASTConsumer::HandleSerializationRoot.
//
//===----------------------------------------------------------------------===//

#include "clang/AST/ASTConsumer.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/Driver/CreateInvocationFromArgs.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendActions.h"
#include "clang/Frontend/MultiplexConsumer.h"
#include "clang/Sema/Sema.h"
#include "clang/Sema/SemaConsumer.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"

#include "gtest/gtest.h"

using namespace llvm;
using namespace clang;

namespace {

/// Finds the class template specialization Tmpl<int> at the end of the
/// translation unit and asks for it to be written.
class AddRootConsumer : public SemaConsumer {
  Sema *S = nullptr;

public:
  void InitializeSema(Sema &SemaRef) override { S = &SemaRef; }
  void ForgetSema() override { S = nullptr; }

  void HandleTranslationUnit(ASTContext &Ctx) override {
    ASSERT_TRUE(S);
    auto *TD = dyn_cast_or_null<ClassTemplateDecl>(
        Ctx.getTranslationUnitDecl()->lookup(&Ctx.Idents.get("Tmpl")).front());
    ASSERT_TRUE(TD);
    TemplateArgument Arg(Ctx.IntTy);
    void *InsertPos = nullptr;
    ClassTemplateSpecializationDecl *Spec =
        TD->findSpecialization(Arg, InsertPos);
    ASSERT_TRUE(Spec);
    S->getASTConsumer().HandleSerializationRoot(Spec);
  }
};

class GenerateModuleWithRootAction : public GenerateModuleFromModuleMapAction {
  bool AddRoot;

public:
  explicit GenerateModuleWithRootAction(bool AddRoot) : AddRoot(AddRoot) {}

  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &CI,
                                                 StringRef InFile) override {
    std::vector<std::unique_ptr<ASTConsumer>> Consumers;
    // The consumer asking for the root has to run first.
    if (AddRoot)
      Consumers.push_back(std::make_unique<AddRootConsumer>());
    Consumers.push_back(
        GenerateModuleFromModuleMapAction::CreateASTConsumer(CI, InFile));
    return std::make_unique<MultiplexConsumer>(std::move(Consumers));
  }
};

class SerializationRootTest : public ::testing::Test {
  void SetUp() override {
    ASSERT_FALSE(
        sys::fs::createUniqueDirectory("serialization-root-test", TestDir));
    addFile("module.modulemap", "module M { header \"m.h\" }\n");
    // Only the signature of the losing candidate f<int>(int, long) refers to
    // Tmpl<int>.
    addFile("m.h", R"cpp(
template <typename T> struct Tmpl { using type = long; };
template <typename T> int f(T, int) { return 1; }
template <typename T> int f(T, typename Tmpl<T>::type) { return 2; }
inline int g() { return f(0, 0); }
)cpp");
  }

  void TearDown() override { sys::fs::remove_directories(TestDir); }

public:
  SmallString<256> TestDir;

  void addFile(StringRef Path, StringRef Contents) {
    SmallString<256> AbsPath(TestDir);
    sys::path::append(AbsPath, Path);
    std::error_code EC;
    raw_fd_ostream OS(AbsPath, EC);
    ASSERT_FALSE(EC);
    OS << Contents;
  }

  std::string buildModule(bool AddRoot, bool Skip = true) {
    CreateInvocationOptions CIOpts;
    CIOpts.VFS = vfs::createPhysicalFileSystem();
    DiagnosticOptions DiagOpts;
    IntrusiveRefCntPtr<DiagnosticsEngine> Diags =
        CompilerInstance::createDiagnostics(*CIOpts.VFS, DiagOpts);
    CIOpts.Diags = Diags;

    std::string PCMPath = (TestDir + "/M.pcm").str();
    std::vector<const char *> Args = {"clang++",
                                      "-std=c++20",
                                      "-fmodules",
                                      "-Xclang",
                                      "-emit-module",
                                      "-Xclang",
                                      "-fmodule-name=M",
                                      "-x",
                                      "c++",
                                      "-working-directory",
                                      TestDir.c_str(),
                                      "module.modulemap",
                                      "-o",
                                      PCMPath.c_str()};
    if (Skip) {
      Args.push_back("-Xclang");
      Args.push_back("-fmodules-skip-unreferenced-implicit-instantiations");
    }
    std::shared_ptr<CompilerInvocation> Invocation =
        createInvocation(Args, CIOpts);
    EXPECT_TRUE(Invocation);
    if (!Invocation)
      return "";

    CompilerInstance Instance(std::move(Invocation));
    Instance.createVirtualFileSystem(CIOpts.VFS);
    Instance.setDiagnostics(Diags);
    Instance.getFrontendOpts().OutputFile = PCMPath;
    Instance.getFrontendOpts().DisableFree = false;
    GenerateModuleWithRootAction Action(AddRoot);
    EXPECT_TRUE(Instance.ExecuteAction(Action));
    EXPECT_FALSE(Diags->hasErrorOccurred());
    return PCMPath;
  }

  /// Whether an importer of the module finds Tmpl<int> in it.
  bool moduleHasTmplInt(StringRef PCMPath) {
    std::string MapArg =
        ("-fmodule-map-file=" + TestDir + "/module.modulemap").str();
    std::string FileArg = ("-fmodule-file=" + PCMPath).str();
    std::unique_ptr<ASTUnit> AST = tooling::buildASTFromCodeWithArgs(
        "#include \"m.h\"\n",
        {"-std=c++20", "-fmodules", "-fno-implicit-modules", MapArg, FileArg,
         "-I", TestDir.c_str()},
        (TestDir + "/test.cpp").str());
    EXPECT_TRUE(AST);
    if (!AST)
      return false;
    ASTContext &Ctx = AST->getASTContext();
    auto Result =
        Ctx.getTranslationUnitDecl()->lookup(&Ctx.Idents.get("Tmpl"));
    EXPECT_FALSE(Result.empty());
    if (Result.empty())
      return false;
    auto *TD = dyn_cast<ClassTemplateDecl>(Result.front());
    EXPECT_TRUE(TD);
    TemplateArgument Arg(Ctx.IntTy);
    void *InsertPos = nullptr;
    ClassTemplateSpecializationDecl *Spec =
        TD->findSpecialization(Arg, InsertPos);
    return Spec && Spec->isFromASTFile();
  }
};

TEST_F(SerializationRootTest, InstantiationIsWrittenWithoutOption) {
  std::string PCM = buildModule(/*AddRoot=*/false, /*Skip=*/false);
  ASSERT_FALSE(PCM.empty());
  EXPECT_TRUE(moduleHasTmplInt(PCM));
}

TEST_F(SerializationRootTest, UnreferencedInstantiationIsSkipped) {
  std::string PCM = buildModule(/*AddRoot=*/false);
  ASSERT_FALSE(PCM.empty());
  EXPECT_FALSE(moduleHasTmplInt(PCM));
}

TEST_F(SerializationRootTest, RootIsWritten) {
  std::string PCM = buildModule(/*AddRoot=*/true);
  ASSERT_FALSE(PCM.empty());
  EXPECT_TRUE(moduleHasTmplInt(PCM));
}

} // namespace
