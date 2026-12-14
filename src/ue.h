#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "mem.h"

// Unreal Engine 5 access: objects (GUObjectArray), names (FNamePool), reflection, ProcessEvent.
// Everything is found by pattern scan and checked against the data it points to.
namespace zanzo::ue {

// UObject: vtable 0x00, ObjectFlags 0x08, InternalIndex 0x0C, ClassPrivate 0x10, NamePrivate 0x18, OuterPrivate 0x20.
constexpr int kObjFlags = 0x08, kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
// UStruct::SuperStruct, ChildProperties (FField list); UFunction fields (checked against ProcessEvent's code: 0xB0).
constexpr int kStructSuper = 0x40, kStructChildProps = 0x50, kStructSize = 0x58;
constexpr uint32_t RF_ClassDefaultObject = 0x10, RF_ArchetypeObject = 0x20;
constexpr int32_t kRootSet = 1 << 30;  // EInternalObjectFlags::RootSet in FUObjectItem::Flags
constexpr int kFuncFlags = 0xB0, kFuncNumParms = 0xB4, kFuncParmsSize = 0xB6, kFuncRetOffset = 0xB8, kFuncNative = 0xD8;
constexpr uint32_t FUNC_Native = 0x400;

struct Engine {
    uintptr_t objects = 0;      // FUObjectArray
    uintptr_t names = 0;        // FNamePool
    int itemSize = 0;           // sizeof(FUObjectItem)
    int nameLenShift = 0;       // FNameEntryHeader: Len = header >> nameLenShift
    int peSlot = -1;            // vtable slot of UObject::ProcessEvent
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
bool NameOf(uint32_t comparisonIndex, uint32_t number, std::string& out);
std::string ObjName(uintptr_t obj);
std::string ClassName(uintptr_t obj);
std::string PathName(uintptr_t obj);  // /Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached
bool IsLiveObject(uintptr_t obj);     // its InternalIndex points back to it in GUObjectArray

// Several objects by full path name, in one pass over GUObjectArray (0 = not found).
std::vector<uintptr_t> FindObjects(const std::vector<std::string>& paths);

struct Param {
    std::string name, type;
    int offset = 0, size = 0;
};
std::vector<Param> Params(uintptr_t func);  // needs FindFieldLayout first
int ParamOffset(uintptr_t func, const char* name);  // -1 if the function has no such parameter

struct FName {
    uint32_t comparisonIndex = 0, number = 0;
};
// The FName of a text already in the name pool (case-insensitive, number 0), by reading the whole pool: slow, for
// the watch thread. False if the pool does not hold it.
bool FindName(const char* text, FName& out);

// obj's class is cls or derives from it (SuperStruct chain).
bool IsA(uintptr_t obj, uintptr_t cls);
// Keeps obj from being garbage collected (UObject::AddToRoot: the RootSet flag of its FUObjectItem).
bool AddToRoot(uintptr_t obj);
int32_t ItemFlags(uintptr_t obj);

// UObject::ProcessEvent(obj, func, parms) on the calling thread (the game thread). False if it faulted.
bool Call(uintptr_t obj, uintptr_t func, void* parms);

}  // namespace zanzo::ue
