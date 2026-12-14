export module bindgento.plugin;
import std;
import lito.plugin;
import bindgento.clang;
export import :descriptions;

namespace bindgento::plugin
{
struct Outputs {
    std::string declarations, descriptions;
};

class Consumer final : public clang::ASTConsumer {
    Outputs outputs_;

public:
    explicit Consumer(Outputs outputs): outputs_(std::move(outputs)) {}

    void HandleTranslationUnit(clang::ASTContext& context) override {
        if (context.getDiagnostics().hasErrorOccurred() ||
            (outputs_.declarations.empty() && outputs_.descriptions.empty()))
            return;
        const auto unit = outputs_.declarations.empty()
                              ? Unit { .target = lito::plugin::target_triple(context) }
                              : frontend::collect(context);
        if (context.getDiagnostics().hasErrorOccurred()) return;
        if (! outputs_.declarations.empty()) {
            std::ofstream out(outputs_.declarations, std::ios::binary);
            const bool    written = write_unit(out, unit);
            out.close();
            if (! written || ! out) {
                lito::plugin::report_error(
                    context.getDiagnostics(), {}, "cannot write bindgento declaration unit");
                return;
            }
        }
        if (! outputs_.descriptions.empty())
            schema::write_descriptions(context, unit.target, outputs_.descriptions);
    }
};

class Plugin final : public clang::PluginASTAction {
    Outputs outputs_;

    auto CreateASTConsumer(clang::CompilerInstance&, llvm::StringRef)
        -> std::unique_ptr<clang::ASTConsumer> override {
        return std::make_unique<Consumer>(std::move(outputs_));
    }

    bool ParseArgs(const clang::CompilerInstance&  compiler,
                   const std::vector<std::string>& args) override {
        outputs_ = {};
        for (const auto& arg : args) {
            llvm::StringRef path(arg);
            std::string*    output = nullptr;
            if (path.consume_front("output=declarations="))
                output = &outputs_.declarations;
            else if (path.consume_front("output=descriptions="))
                output = &outputs_.descriptions;
            if (! output || path.empty() || ! output->empty()) {
                lito::plugin::report_error(
                    compiler.getDiagnostics(),
                    {},
                    "bindgento-plugin expects distinct output=declarations=<path> or "
                    "output=descriptions=<path> arguments");
                return false;
            }
            *output = path.str();
        }
        if (! outputs_.declarations.empty() && outputs_.declarations == outputs_.descriptions) {
            lito::plugin::report_error(
                compiler.getDiagnostics(), {}, "bindgento-plugin requires distinct output paths");
            return false;
        }
        return true;
    }

    auto getActionType() -> ActionType override { return AddBeforeMainAction; }
};

clang::FrontendPluginRegistry::Add<Plugin> plugin("bindgento-plugin",
                                                  "collects declarations and serde descriptions");
} // namespace bindgento::plugin
