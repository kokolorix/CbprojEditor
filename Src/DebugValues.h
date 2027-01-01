#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/// Reads the variables of a program that is being debugged, from its memory and the types in its .pdb files.
///
/// It uses the dbghelp.dll that the debug engine has loaded, which allows only one thread at a time: that of Debugger.
namespace debug {

/// Where a value is, and what it is.
struct Object {
    ULONG64 module = 0; ///< Its base address, for the type.
    ULONG type = 0;
    ULONG64 address = 0;
    std::vector<std::byte> bytes; ///< In place of the address, for a value that is in a register.
    int bitPosition = -1;         ///< Of a bit field.
    ULONG bits = 0;

    /// What is not in the .pdb files has type information of Delphi, which lies in the program.
    enum class Kind {
        Typed,
        Properties, ///< Those of the Delphi object at the address.
        Delphi,     ///< A value with that type information.
        Getter      ///< Likewise, but only the code tells it; the address is that of the object.
    };
    Kind kind = Kind::Typed;
    ULONG64 info = 0;          ///< TTypeInfo.
    ULONG64 code = 0;          ///< For Kind::Getter.
    std::optional<int> index;  ///< Its parameter, if it has one.
    bool raw = false;          ///< Without a visualizer.
};

/// The readable name of a function of Delphi; others stay as they are.
std::wstring FunctionName(std::wstring name);

/// As it is shown.
struct Description {
    std::wstring value;
    std::wstring type;
    bool expandable = false;
};

struct Member {
    std::wstring name;
    Object object;
};

class Values {
public:
    /// @return The number of bytes that could be read.
    using ReadMemory = std::function<size_t(ULONG64 address, void* buffer, size_t size)>;

    /// @param process  The handle that the debug engine has given to dbghelp.dll.
    void Attach(HANDLE process, ReadMemory read);

    Description Describe(const Object& object) const;
    /// What is inside: members, elements, or what a pointer points to.
    std::vector<Member> Children(const Object& object) const;

    std::optional<Object> Dereference(const Object& object) const;
    /// Also of what a pointer points to, and of the classes that it derives from.
    std::optional<Object> Find(const Object& object, const std::wstring& name) const;
    std::optional<Object> Element(const Object& object, long long index) const;
    std::optional<long long> Integer(const Object& object) const;
    /// The object of a class, also that which a pointer points to.
    std::optional<Object> Instance(const Object& object) const;
    /// That object as the one of its class and of each base class, with their names.
    std::vector<Member> Classes(const Object& instance) const;
    /// The function that a method pointer or a getter calls.
    std::wstring SymbolName(ULONG64 address) const;

    /// Where a function of Delphi returns a value of this type.
    enum class ResultPlace { Rax, Xmm, Memory, None };
    ResultPlace DelphiResultPlace(ULONG64 info) const;

    /// Of a class of Delphi and its message, if the address is that of an exception object. Otherwise empty.
    std::wstring DelphiClass(ULONG64 object) const;
    std::wstring DelphiMessage(ULONG64 exception) const;
    /// What a C++ exception of the Itanium ABI is, such as "std::runtime_error: text".
    std::wstring CppException(ULONG64 header) const;

private:
    template <typename T>
    std::optional<T> Info(ULONG64 module, ULONG type, int what) const;
    std::wstring Name(ULONG64 module, ULONG type) const;
    std::vector<ULONG> ChildIds(ULONG64 module, ULONG type) const;
    ULONG Tag(const Object& object) const;
    /// Without typedefs, and a reference becomes what it refers to.
    Object Resolved(Object object) const;
    std::wstring TypeName(ULONG64 module, ULONG type, int depth = 0) const;
    size_t Size(const Object& object) const;

    bool Read(const Object& object, size_t offset, void* buffer, size_t size) const;
    template <typename T>
    std::optional<T> Get(const Object& object, size_t offset = 0) const
    {
        T value{};
        return Read(object, offset, &value, sizeof(value)) ? std::optional(value) : std::nullopt;
    }
    template <typename T>
    std::optional<T> At(ULONG64 address) const
    {
        return Get<T>(Object{.address = address});
    }

    std::wstring Text(ULONG64 address, size_t unit, std::optional<size_t> length, UINT codePage) const;
    std::wstring Basic(const Object& object) const;
    std::wstring Enumerator(const Object& object) const;
    std::wstring Pointer(const Object& object, bool& expandable) const;
    /// Of the strings of C++Builder and of the standard library; nothing for other classes.
    std::optional<std::wstring> StringClass(const Object& object, const std::wstring& name) const;
    std::wstring Summary(const Object& object) const;

    /// The elements of a std::vector or a DynamicArray.
    struct Range {
        ULONG64 begin = 0;
        ULONG64 count = 0;
        ULONG64 size = 0;
        ULONG64 module = 0;
        ULONG type = 0;
    };
    std::optional<Range> Elements(const Object& object, const std::wstring& name) const;
    void AddMembers(const Object& object, std::vector<Member>& members) const;
    std::optional<std::wstring> SetElements(const Object& object, const std::wstring& name) const;

    // See DebugProperties.cpp
    ULONG64 DelphiSelf(ULONG64 object) const;
    ULONG64 DelphiClassInfo(ULONG64 object) const;
    std::wstring DelphiName(ULONG64 address) const;
    ULONG64 DelphiTypeData(ULONG64 info) const;
    std::optional<size_t> DelphiSize(ULONG64 info) const;
    std::wstring DelphiEnumerator(ULONG64 info, long long value) const;
    std::optional<Member> DelphiProperty(ULONG64 object, ULONG64 property) const;
    std::vector<Member> DelphiProperties(ULONG64 object) const;
    Description DescribeDelphi(const Object& object) const;
    ULONG64 DelphiTarget(const Object& object) const;
    std::optional<long long> DelphiInteger(const Object& object) const;

    HANDLE process_ = nullptr;
    ReadMemory read_;
};

} // namespace debug
