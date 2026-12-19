#pragma once
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "mem.h"

// Unreal Engine 5 access: objects (GUObjectArray), names (FNamePool), reflection, ProcessEvent.
// Everything is found by pattern scan and checked against the data it points to.
namespace zanzo::ue {

// UObject: vtable 0x00, ObjectFlags 0x08, InternalIndex 0x0C, ClassPrivate 0x10, NamePrivate 0x18, OuterPrivate 0x20.
constexpr int kObjFlags = 0x08, kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
// UStruct::SuperStruct, ChildProperties (FField list); UFunction fields (checked against ProcessEvent's code: 0xB0).
constexpr int kStructSuper = 0x40, kStructChildProps = 0x50, kStructSize = 0x58;  // UStruct::PropertiesSize
constexpr uint32_t RF_ClassDefaultObject = 0x10, RF_ArchetypeObject = 0x20;
constexpr int kFuncFlags = 0xB0, kFuncParmsSize = 0xB6;
constexpr uint32_t FUNC_Native = 0x400;

struct Engine {
    uintptr_t objects = 0;  // FUObjectArray
    uintptr_t names = 0;    // FNamePool
    int itemSize = 0;       // sizeof(FUObjectItem)
    int nameLenShift = 0;   // FNameEntryHeader: Len = header >> nameLenShift
    int peSlot = -1;        // vtable slot of UObject::ProcessEvent
    uintptr_t processEvent = 0;
    // FField / FProperty layout (found on a known function's parameters)
    int fieldNext = 0, fieldName = 0, propElemSize = 0, propOffset = 0;
};
extern Engine E;

// Step 1, at load: find the globals' addresses by pattern (their content is filled later by the engine).
bool FindGlobals(const Module& exe, std::string& report);
// Step 2: true once the engine has filled them (names and objects are there); fills the layout.
bool Ready(std::string& report);
// Step 3: the vtable slot of ProcessEvent and its address (from Default__Object's vtable).
bool FindProcessEvent(const Module& exe, std::string& report);
// Step 4: FField layout, from a function whose first parameter name is known.
bool FindFieldLayout(uintptr_t func, const char* firstParam, std::string& report);

int32_t NumObjects();
uintptr_t ObjectAt(int32_t index);
// Calls visit(obj) for every object of GUObjectArray, in index order (watch thread: a whole pass is slow). A visit
// that returns bool stops the pass by returning false.
template <class Visit>
void ForEachObject(Visit&& visit) {
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        uintptr_t obj = ObjectAt(i);
        if (!obj) continue;
        if constexpr (std::is_same_v<std::invoke_result_t<Visit&, uintptr_t>, bool>) {
            if (!visit(obj)) return;
        } else {
            visit(obj);
        }
    }
}
bool NameOf(uint32_t comparisonIndex, uint32_t number, std::string& out);
std::string ObjName(uintptr_t obj);

// An FName as a game function takes it (8 bytes: comparison index, number).
struct FName {
    uint32_t comparisonIndex = 0, number = 0;
};
// The FName of a text already in the name pool (case-insensitive, number 0), by reading the whole pool: slow, for
// the watch thread. False if the pool does not hold it.
bool FindName(const char* text, FName& out);
std::string ClassName(uintptr_t obj);
std::string PathName(uintptr_t obj);  // /Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached

// Several objects by full path name, in one pass over GUObjectArray (0 = not found).
std::vector<uintptr_t> FindObjects(const std::vector<std::string>& paths);

struct Param {
    std::string name, type;
    int offset = 0, size = 0;
};
std::vector<Param> Params(uintptr_t func);          // needs FindFieldLayout first
int ParamOffset(uintptr_t func, const char* name);  // -1 if the function has no such parameter

// The most bytes of parameters a Call takes (the largest used: K2_SetWorldTransform's 337, Zanzo.log's UNREAL lines).
constexpr size_t kMaxParmsSize = 512;

// A function's parameters as reflection gives them, and the size of the buffer it takes: read once (watch thread),
// never changed after; each call's Parms points to it. Parameters that do not fit in the size the function gives (the
// game would write its return value or an out parameter past the buffer: a layout moved by an update), or a size over
// kMaxParmsSize, are an error from the start: the function is not called.
class Layout {
   public:
    Layout() noexcept = default;                     // not read yet: an error
    Layout(std::vector<Param> params, size_t size);  // for the tests and For
    static Layout For(uintptr_t func);               // needs FindFieldLayout first; func 0: an error

    const Param* Find(const char* name) const;
    size_t Size() const { return size_; }
    bool Ok() const { return read_ && error_.empty(); }
    std::string Error() const { return read_ ? error_ : "(layout): not read"; }  // "" if Ok

   private:
    void Fail(const char* name, const std::string& why);

    std::vector<Param> params_;
    size_t size_ = 0;
    std::string error_;
    bool read_ = false;
};

// One call's parameters, on a function's Layout: a zeroed buffer of its size, inside the object (no allocation: a
// call's parameters live on the stack), 16-byte aligned as FTransform wants; each value put by name at its
// parameter's offset once its size (and its type, when given) is the one reflection says. What could not be set is
// kept for the log (only then is text made).
class Parms {
   public:
    explicit Parms(const Layout& layout) noexcept;

    template <class T>
    bool Set(const char* name, const T& value, const char* type = nullptr) {
        static_assert(std::is_trivially_copyable_v<T>);
        return Put(name, &value, sizeof value, type);
    }
    // A value the call wrote back (ReturnValue, an out parameter).
    template <class T>
    bool Get(const char* name, T& value) const {
        static_assert(std::is_trivially_copyable_v<T>);
        return Take(name, &value, sizeof value);
    }
    // Another call's parameter (a struct whose size reflection gives: FSoftObjectPath, TSoftObjectPtr) given as
    // this one's: its bytes copied when both are there with the same size (and this one's type, when given).
    bool CopyFrom(const char* name, const Parms& from, const char* fromName, const char* type = nullptr);
    void* Data() { return buf_; }
    size_t Size() const { return size_; }
    bool Ok() const { return layout_->Ok() && errors_.empty(); }
    std::string Errors() const;  // the layout's error, then "Owner: 4 bytes given, 8 expected; ..."

   private:
    bool Put(const char* name, const void* src, size_t size, const char* type);
    bool Take(const char* name, void* dst, size_t size) const;
    void Fail(const char* name, const std::string& why);

    alignas(16) uint8_t buf_[kMaxParmsSize];  // first: no padding before it (512 + 8 + 8 + 32 bytes, a multiple of 16)
    const Layout* layout_;
    size_t size_;
    std::string errors_;
};

// obj's class is cls or derives from it (SuperStruct chain).
bool IsA(uintptr_t obj, uintptr_t cls);
// obj is a live object: its InternalIndex, within the array's count, points back to it in GUObjectArray (an object
// destroyed since is not).
bool IsLiveObject(uintptr_t obj);

// UObject::AddToRoot: the object kept loaded for the session, the garbage collector never takes it
// (EInternalObjectFlags RootSet, 1 << 30 in UE 5.0-5.2, in its FUObjectItem's flags). Game thread (the collector runs
// there). False if its item is not found where its InternalIndex says.
bool AddToRoot(uintptr_t obj);
bool IsRooted(uintptr_t obj);

// UObject::ProcessEvent(obj, func, parms) on the calling thread, which must be the game thread: from the hook's
// callback (a ProcessEvent this causes on a hooked object does not run the callback again). False if it faulted (the
// fault in `fault`, if given) or there is nothing to call.
bool Call(uintptr_t obj, uintptr_t func, void* parms, Fault* fault = nullptr);

}  // namespace zanzo::ue
