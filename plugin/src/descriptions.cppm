export module bindgento.plugin:descriptions;
import std;
import lito.plugin;
import bindgento.serde.protocol;

namespace bindgento::schema
{
auto model_declaration(const clang::TemplateArgument& argument) -> const clang::TagDecl* {
    if (argument.getKind() != clang::TemplateArgument::Declaration) return nullptr;
    const auto* model = llvm::dyn_cast<clang::FunctionDecl>(argument.getAsDecl());
    if (! model || lito::plugin::module_name(*model) != "bindgento.serde.protocol" ||
        model->getQualifiedNameAsString() != "bindgento::schema::model")
        return nullptr;
    const auto* args = model->getTemplateSpecializationArgs();
    if (! args || args->size() != 1 || args->get(0).getKind() != clang::TemplateArgument::Type)
        return nullptr;
    return args->get(0).getAsType().getCanonicalType()->getAsTagDecl();
}

void write_descriptions(clang::ASTContext& context,
                        std::string_view   target,
                        const std::string& path) {
    std::ofstream out(path, std::ios::binary);
    out << "bindgento-serde " << version << ' ' << target << '\n';
    for (const auto* decl : context.getTranslationUnitDecl()->noload_decls()) {
        const auto* var = llvm::dyn_cast<clang::VarDecl>(decl);
        if (! var || var->isFromASTFile() || ! var->isConstexpr()) continue;
        const auto* type = var->getType()->getAsCXXRecordDecl();
        if (! type) continue;
        const auto* packet = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(type);
        if (! packet) continue;
        const auto* provider = packet->getSpecializedTemplate();
        if (lito::plugin::module_name(*provider) != "bindgento.serde.protocol" ||
            provider->getQualifiedNameAsString() != "bindgento::schema::Description")
            continue;
        const auto args = packet->getTemplateArgs().asArray();
        if (args.size() != 3 || args[0].getKind() != clang::TemplateArgument::Declaration ||
            args[1].getKind() != clang::TemplateArgument::Integral ||
            args[2].getKind() != clang::TemplateArgument::Pack ||
            args[2].pack_size() > max_definitions) {
            lito::plugin::report_error(
                context.getDiagnostics(), var->getLocation(), "invalid description");
            return;
        }
        const auto* fn    = llvm::dyn_cast<clang::FunctionDecl>(args[0].getAsDecl());
        const auto  owner = fn ? lito::plugin::module_name(*fn) : llvm::StringRef {};
        if (owner.empty()) {
            lito::plugin::report_error(
                context.getDiagnostics(), var->getLocation(), "missing function owner");
            return;
        }
        const auto  length   = args[1].getAsIntegral().getZExtValue();
        const auto* value    = var->evaluateValue();
        auto        identity = lito::plugin::declaration_usr(*fn->getCanonicalDecl());
        if (identity.empty() || ! value || ! value->isStruct() ||
            value->getStructNumFields() != 1 || length > max_bytes) {
            lito::plugin::report_error(
                context.getDiagnostics(), var->getLocation(), "invalid constexpr serde request");
            return;
        }
        const auto& bytes = value->getStructField(0);
        if (! bytes.isArray() || bytes.getArrayInitializedElts() != length) {
            lito::plugin::report_error(
                context.getDiagnostics(), var->getLocation(), "incomplete serde bytes");
            return;
        }
        out << owner.str() << ' ' << std::quoted(identity.str().str()) << ' ' << args[2].pack_size()
            << ' ';
        for (const auto& argument : args[2].pack_elements()) {
            const auto* decl   = model_declaration(argument);
            const auto  module = decl ? lito::plugin::module_name(*decl) : llvm::StringRef {};
            if (module.empty()) {
                lito::plugin::report_error(
                    context.getDiagnostics(), var->getLocation(), "missing serde model owner");
                return;
            }
            auto usr = lito::plugin::declaration_usr(*decl->getCanonicalDecl());
            if (usr.empty()) {
                lito::plugin::report_error(
                    context.getDiagnostics(), var->getLocation(), "missing serde model identity");
                return;
            }
            out << module.str() << ' ' << std::quoted(usr.str().str()) << ' ';
        }
        out << length << ':';
        for (unsigned i = 0; i < length; ++i) {
            const auto& byte = bytes.getArrayInitializedElt(i);
            if (! byte.isInt()) {
                lito::plugin::report_error(
                    context.getDiagnostics(), var->getLocation(), "invalid serde byte");
                return;
            }
            out.put(static_cast<char>(byte.getInt().getZExtValue()));
        }
        out << '\n';
    }
    out.close();
    if (! out)
        lito::plugin::report_error(context.getDiagnostics(), {}, "cannot write serde descriptions");
}
} // namespace bindgento::schema
