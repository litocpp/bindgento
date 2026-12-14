export module bindgento.clang;
export import bindgento;
import std;
import lito.plugin;

export namespace bindgento::frontend
{
class Collector {
    std::unordered_map<const clang::TagDecl*, Type> refs_;
    std::vector<const clang::TagDecl*>              pending_;

    template<class Item>
    static void locate(const clang::Decl& decl, Item& item) {
        const auto location = lito::plugin::declaration_location(decl);
        if (location.isValid()) {
            item.source = location.getFilename();
            item.line   = location.getLine();
        }
    }

    inline auto container(const clang::ClassTemplateSpecializationDecl& spec, std::size_t depth)
        -> std::optional<Type> {
        const auto* templ  = spec.getSpecializedTemplate();
        auto        module = lito::plugin::module_name(*templ);
        const auto  name   = templ->getQualifiedNameAsString();
        const auto  args   = spec.getTemplateArgs().asArray();
        using Arg          = clang::TemplateArgument;
        if (args.empty() || args.front().getKind() != Arg::Type) return {};
        if (module == "rstd.core" && name == "rstd::option::Option" && args.size() == 1)
            return Type {
                Kind::Optional, "Option", {}, {}, { type(args.front().getAsType(), depth + 1) }
            };
        if (module == "rstd.core" && name == "rstd::result::Result" && args.size() == 2 &&
            args[1].getKind() == Arg::Type)
            return Type { Kind::Result,
                          "Result",
                          {},
                          {},
                          { type(args[0].getAsType(), depth + 1),
                            type(args[1].getAsType(), depth + 1) } };
        if (module == "rstd.serde" && name == "rstd::serde::TaggedOption" && args.size() == 1)
            return Type {
                Kind::TaggedOption, "TaggedOption", {}, {}, { type(args[0].getAsType(), depth + 1) }
            };
        if (module == "rstd.alloc" && name == "alloc::collections::BTreeMap" && args.size() == 3 &&
            args[1].getKind() == Arg::Type && args[2].getKind() == Arg::Type) {
            auto* allocator = args[2].getAsType()->getAsCXXRecordDecl();
            if (allocator && lito::plugin::module_name(*allocator) == "rstd.alloc" &&
                allocator->getQualifiedNameAsString() == "alloc::Global" &&
                type(args.front().getAsType(), depth + 1).kind == Kind::String)
                return Type {
                    Kind::Map, "BTreeMap", {}, {}, { type(args[1].getAsType(), depth + 1) }
                };
        }
        if (module == "rstd.alloc" && name == "alloc::vec::Vec" && args.size() == 2 &&
            args[1].getKind() == Arg::Type) {
            auto* allocator = args[1].getAsType()->getAsCXXRecordDecl();
            if (allocator && lito::plugin::module_name(*allocator) == "rstd.alloc" &&
                allocator->getQualifiedNameAsString() == "alloc::Global")
                return Type {
                    Kind::Sequence, "Vec", {}, {}, { type(args.front().getAsType(), depth + 1) }
                };
        }
        return {};
    }

    inline auto named(const clang::TagDecl& tag, Kind kind) -> Type {
        auto* key = tag.getCanonicalDecl();
        if (auto it = refs_.find(key); it != refs_.end()) return it->second;
        auto       name   = tag.getQualifiedNameAsString();
        const auto module = lito::plugin::module_name(tag);
        if (module.empty() || ! qualified(name, "::") || ! lito::plugin::is_exported_tag(tag))
            return { Kind::Unknown, std::move(name) };
        auto identity = lito::plugin::declaration_usr(*key).str().str();
        if (identity.empty()) return { Kind::Unknown, std::move(name) };
        Type result { kind, std::move(name), module.str(), std::move(identity) };
        refs_.emplace(key, result);
        if (const auto* definition = tag.getDefinition()) pending_.push_back(definition);
        return result;
    }

    inline auto fields(const clang::CXXRecordDecl& record, Definition& def) -> bool {
        if (! lito::plugin::is_field_aggregate(record)) return false;
        for (const auto* field : record.fields()) {
            auto name = field->getNameAsString();
            if (! identifier(name)) return false;
            def.fields.push_back({ std::move(name), type(field->getType()) });
        }
        return true;
    }

    static inline auto variants(const clang::EnumDecl& enumeration, Definition& def) -> bool {
        if (! lito::plugin::has_distinct_values(enumeration)) return false;
        for (const auto* entry : enumeration.enumerators()) {
            auto name = entry->getNameAsString();
            if (! identifier(name)) return false;
            def.variants.push_back(std::move(name));
        }
        return ! def.variants.empty();
    }

public:
    inline auto type(clang::QualType value, std::size_t depth = 0) -> Type {
        const auto canonical = value.getCanonicalType();
        if (depth < max_type_depth && canonical->isLValueReferenceType()) {
            auto pointee = canonical->getPointeeType();
            if (pointee.isConstQualified() && ! pointee.isVolatileQualified())
                return Type { Kind::ConstRef,
                              "const&",
                              {},
                              {},
                              { type(pointee.getUnqualifiedType(), depth + 1) } };
        }
        if (canonical.hasQualifiers() || canonical->isReferenceType())
            return { Kind::Unknown, value.getAsString() };
        if (canonical->isVoidType()) return { Kind::Void, "void" };
        if (canonical->isBooleanType()) return { Kind::Bool, "bool" };
        if (const auto* builtin = llvm::dyn_cast<clang::BuiltinType>(canonical.getTypePtr())) {
            using Builtin = clang::BuiltinType;
            switch (builtin->getKind()) {
            case Builtin::SChar: return { Kind::SignedChar, "signed char" };
            case Builtin::UChar: return { Kind::UnsignedChar, "unsigned char" };
            case Builtin::Short: return { Kind::Short, "short" };
            case Builtin::UShort: return { Kind::UShort, "unsigned short" };
            case Builtin::Int: return { Kind::Int, "int" };
            case Builtin::UInt: return { Kind::UInt, "unsigned int" };
            case Builtin::Float: return { Kind::Float, "float" };
            case Builtin::Double: return { Kind::Double, "double" };
            default: break;
            }
        }
        if (const auto* tag = canonical->getAsEnumDecl()) return named(*tag, Kind::Enum);
        const auto* record = canonical->getAsCXXRecordDecl();
        if (! record) return { Kind::Unknown, value.getAsString() };
        if (const auto* spec = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record)) {
            if (depth < max_type_depth)
                if (auto result = container(*spec, depth)) return std::move(*result);
            return { Kind::Unknown, value.getAsString() };
        }
        const auto module = lito::plugin::module_name(*record);
        const auto name   = record->getQualifiedNameAsString();
        if (module == "rstd.basic" && name == "rstd::empty") return { Kind::Unit, "empty" };
        if (module == "rstd.core" && name == "I8") return { Kind::I8, "i8" };
        if (module == "rstd.core" && name == "I16") return { Kind::I16, "i16" };
        if (module == "rstd.core" && name == "U8") return { Kind::U8, "u8" };
        if (module == "rstd.core" && name == "U16") return { Kind::U16, "u16" };
        if (module == "rstd.core" && name == "F32") return { Kind::F32, "f32" };
        if (module == "rstd.core" && name == "F64") return { Kind::F64, "f64" };
        if (module == "rstd.core" && name == "I64") return { Kind::I64, "i64" };
        if (module == "rstd.core" && name == "U64") return { Kind::U64, "u64" };
        if (module == "rstd.core" && name == "I32") return { Kind::I32, "i32" };
        if (module == "rstd.core" && name == "U32") return { Kind::U32, "u32" };
        if (module == "rstd.alloc" && name == "alloc::string::String")
            return { Kind::String, "String" };
        return named(*record, Kind::Record);
    }

    inline auto describe(const clang::FunctionDecl& function) -> Declaration {
        Declaration result;
        result.name     = function.getQualifiedNameAsString();
        result.identity = lito::plugin::declaration_usr(*function.getCanonicalDecl()).str().str();
        if (result.identity.empty())
            lito::plugin::report_error(function.getASTContext().getDiagnostics(),
                                       function.getLocation(),
                                       "cannot identify binding declaration " + result.name);
        locate(function, result);
        result.result = type(function.getReturnType());
        for (const auto* parameter : function.parameters())
            result.parameters.push_back(
                { parameter->getNameAsString(), type(parameter->getType().getUnqualifiedType()) });
        return result;
    }

    inline auto definitions() && -> std::vector<Definition> {
        std::vector<Definition> result;
        // Processing fields can enqueue more definitions, including mutual references.
        for (std::size_t i = 0; i < pending_.size(); ++i) {
            const auto* decl = pending_[i];
            Definition  def { refs_.at(decl->getCanonicalDecl()) };
            locate(*decl, def);
            if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(decl)) {
                if (! fields(*record, def)) continue;
            } else if (! variants(*llvm::cast<clang::EnumDecl>(decl), def))
                continue;
            result.push_back(std::move(def));
        }
        return result;
    }
};

using Extension = llvm::function_ref<
    void(const std::string&, const clang::FunctionDecl&, Declaration&, Collector&)>;

inline auto collect(const clang::ASTContext& context, Extension extend = nullptr) -> Unit {
    Unit unit;
    unit.target  = lito::plugin::target_triple(context);
    auto* module = context.getCurrentNamedModule();
    if (! module || ! module->isModuleInterfaceUnit()) return unit;
    unit.module = module->getPrimaryModuleInterfaceName().str();
    Collector collector;
    for (const auto* function : lito::plugin::exported_functions(context)) {
        auto& declaration = unit.declarations.emplace_back(collector.describe(*function));
        if (extend) extend(unit.module, *function, declaration, collector);
    }
    unit.definitions = std::move(collector).definitions();
    return unit;
}
} // namespace bindgento::frontend
