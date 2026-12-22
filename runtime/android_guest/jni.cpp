#include "jni.h"
#include <deque>
#include <map>
#include <mutex>
#include <set>

using namespace android;

namespace
{
    // The entries of JNINativeInterface (the Java Native Interface specification, "Interface Function Table").
    constexpr uint32_t Entries = 233;

    struct Object
    {
        std::string className;
        std::string text; // a string's, or a method's "class.name(signature)result"
        uint32_t address = 0, size = 0; // a buffer's or an array's
        uint32_t copy = 0; // GetStringUTFChars' copy
    };
    std::recursive_mutex g_mutex;
    std::deque<Object> g_objects(1); // by reference; never freed: a game makes few of them
    // shortcut: references are never reclaimed, free the local ones if a game makes some every frame.
    std::map<std::string, uint32_t> g_names; // classes and methods, each found once
    std::map<std::string, jni::Method> g_answers;
    std::map<std::string, uint32_t> g_natives; // RegisterNatives'

    uint32_t Add(Object object)
    {
        std::lock_guard lock(g_mutex);
        g_objects.push_back(std::move(object));
        return uint32_t(g_objects.size() - 1);
    }
    uint32_t AddNamed(const std::string& className, const std::string& name)
    {
        std::lock_guard lock(g_mutex);
        uint32_t& reference = g_names[className + ":" + name];
        if (reference == 0)
            reference = Add({ className, name });
        return reference;
    }
    Object& Get(uint32_t reference)
    {
        std::lock_guard lock(g_mutex);
        return g_objects[reference < g_objects.size() ? reference : 0];
    }

    uint64_t CallMethod(uint32_t object, uint32_t method, VarArgs& arguments)
    {
        const std::string name = Get(method).text;
        jni::Method answer;
        {
            std::lock_guard lock(g_mutex);
            auto it = g_answers.find(name);
            if (it == g_answers.end())
                it = g_answers.find("*" + name.substr(std::min(name.find('.'), name.size())));
            if (it != g_answers.end())
                answer = it->second;
            else if (static std::set<std::string> seen; seen.insert(name).second)
                Log("Java method without an answer: %s", name.c_str());
        }
        return answer ? answer(object, arguments) : 0;
    }

    // ---- The table's functions; the first argument is always the JNIEnv.
    template <uint32_t Index>
    void Missing(ArmContext& __restrict ctx, uint8_t*)
    {
        Log("JNI function %u is not implemented (from before %08X)", Index, ctx.r[14]);
        ctx.r[0] = ctx.r[1] = 0;
    }

    uint32_t FindClass(uint32_t, const char* name) { return AddNamed("class", name); }
    uint32_t GetObjectClass(uint32_t, uint32_t object) { return AddNamed("class", Get(object).className); }
    uint32_t GetMethod(uint32_t, uint32_t type, const char* name, const char* signature)
    {
        return AddNamed("method", Get(type).text + "." + name + signature);
    }
    uint32_t GetField(uint32_t, uint32_t type, const char* name, const char*)
    {
        return AddNamed("field", Get(type).text + "." + name);
    }
    // A field's value is answered like a method, by "class.name".
    uint64_t FieldValue(uint32_t, uint32_t object, uint32_t field)
    {
        VarArgs none(Arguments(Current().ctx));
        return CallMethod(object, field, none);
    }
    // shortcut: every object is taken for an instance of every class; compare the classes if a game branches on it.
    uint32_t IsInstance() { return 1; }
    uint64_t CallDots(uint32_t, uint32_t object, uint32_t method, VarArgs arguments)
    {
        return CallMethod(object, method, arguments);
    }
    uint64_t CallList(uint32_t, uint32_t object, uint32_t method, uint32_t list)
    {
        VarArgs arguments(Arguments(Current().ctx), list);
        return CallMethod(object, method, arguments);
    }
    uint64_t CallValues(uint32_t, uint32_t object, uint32_t method, uint32_t values)
    {
        VarArgs arguments = VarArgs::Values(Arguments(Current().ctx), values);
        return CallMethod(object, method, arguments);
    }
    // A java.lang.reflect.Method or Field is answered as a string naming it as GetMethodID or GetFieldID would.
    uint32_t FromReflectedMethod(uint32_t, uint32_t reflected) { return AddNamed("method", Get(reflected).text); }
    uint32_t FromReflectedField(uint32_t, uint32_t reflected) { return AddNamed("field", Get(reflected).text); }
    uint32_t NewObjectList(uint32_t, uint32_t type) { return Add({ Get(type).text, "" }); }
    uint32_t Same(uint32_t, uint32_t object) { return object; }
    uint32_t Nothing() { return 0; }
    uint32_t IsSame(uint32_t, uint32_t a, uint32_t b) { return a == b; }
    uint32_t NewStringUtf(uint32_t, const char* text) { return text != nullptr ? jni::NewString(text) : 0; }
    uint32_t StringLength(uint32_t, uint32_t object) { return uint32_t(Get(object).text.size()); }
    uint32_t StringChars(uint32_t, uint32_t object, uint8_t* isCopy)
    {
        if (isCopy != nullptr)
            *isCopy = 1;
        return CopyString(Get(object).text);
    }
    void ReleaseStringChars(uint32_t, uint32_t, uint32_t chars) { Free(chars); }
    uint32_t ArrayLength(uint32_t, uint32_t object) { return Get(object).size; }
    template <uint32_t ElementSize>
    uint32_t NewArray(uint32_t, uint32_t length)
    {
        Object array{ "array", "" };
        array.address = AllocateZeroed(length * ElementSize);
        array.size = length;
        return Add(array);
    }
    uint32_t ArrayElements(uint32_t, uint32_t object, uint8_t* isCopy)
    {
        if (isCopy != nullptr)
            *isCopy = 0;
        return Get(object).address;
    }
    uint32_t DirectBufferAddress(uint32_t, uint32_t object) { return Get(object).address; }
    template <uint32_t ElementSize>
    void GetRegion(uint32_t, uint32_t object, uint32_t start, uint32_t count, uint8_t* to)
    {
        const Object& array = Get(object);
        if (uint64_t(start) + count <= array.size)
            memcpy(to, g_base + array.address + start * ElementSize, size_t(count) * ElementSize);
    }
    template <uint32_t ElementSize>
    void SetRegion(uint32_t, uint32_t object, uint32_t start, uint32_t count, const uint8_t* from)
    {
        const Object& array = Get(object);
        if (uint64_t(start) + count <= array.size)
            memcpy(g_base + array.address + start * ElementSize, from, size_t(count) * ElementSize);
    }
    uint32_t ObjectElement(uint32_t, uint32_t object, uint32_t index)
    {
        const Object& array = Get(object);
        return index < array.size ? Host<uint32_t>(array.address)[index] : 0;
    }
    uint32_t NewDirectBuffer(uint32_t, uint32_t address, uint32_t, uint64_t size)
    {
        return jni::NewBuffer(address, uint32_t(size));
    }
    uint32_t RegisterNatives(uint32_t, uint32_t type, const uint32_t* methods, uint32_t count)
    {
        std::lock_guard lock(g_mutex);
        for (uint32_t i = 0; i < count; i++)
        {
            const std::string name = Get(type).text + "." + Host<char>(methods[i * 3]) + Host<char>(methods[i * 3 + 1]);
            Log("native method %s at %08X", name.c_str(), methods[i * 3 + 2]);
            g_natives[name] = methods[i * 3 + 2];
        }
        return 0;
    }
    uint32_t GetMachine(uint32_t, uint32_t* to)
    {
        *to = jni::VirtualMachine();
        return 0;
    }
    uint32_t Version() { return 0x00010006; }
    uint32_t GetEnvironment(uint32_t, uint32_t* to)
    {
        *to = jni::Environment();
        return 0;
    }

    template <uint32_t... Index>
    void FillMissing(uint32_t* table, std::integer_sequence<uint32_t, Index...>)
    {
        ((table[Index] = AddFunction(Missing<Index>)), ...);
    }

}

namespace android::jni
{
    uint32_t VirtualMachine()
    {
        static const uint32_t machine = MakeTable(8, [](uint32_t* table) {
            table[3] = AddFunction(Entry<Nothing>);
            table[4] = AddFunction(Entry<GetEnvironment>); // AttachCurrentThread
            table[5] = AddFunction(Entry<Nothing>); // DetachCurrentThread
            table[6] = table[7] = table[4]; // GetEnv, AttachCurrentThreadAsDaemon
        });
        return machine;
    }

    uint32_t Environment()
    {
        static const uint32_t environment = MakeTable(Entries, [](uint32_t* table) {
            FillMissing(table, std::make_integer_sequence<uint32_t, Entries>());
            auto set = [&](std::initializer_list<uint32_t> entries, ArmFunc* function) {
                const uint32_t address = AddFunction(function);
                for (const uint32_t entry : entries)
                    table[entry] = address;
            };
            set({ 4 }, Entry<Version>);
            set({ 6 }, Entry<FindClass>);
            set({ 7 }, Entry<FromReflectedMethod>);
            set({ 8 }, Entry<FromReflectedField>);
            // Exceptions, frames, releases and monitors: nothing to do.
            set({ 15, 16, 17, 19, 22, 23, 26, 191, 192, 193, 194, 195, 196, 197, 198, 217, 218, 223, 227, 228 },
                Entry<Nothing>);
            set({ 20, 21, 25, 226 }, Entry<Same>); // PopLocalFrame and the New...Ref functions
            set({ 24 }, Entry<IsSame>);
            // Set<Type>Field and SetStatic<Type>Field: the answers do not change.
            for (const uint32_t first : { 104u, 154u })
                for (uint32_t i = 0; i < 9; i++)
                    table[first + i] = AddFunction(Entry<Nothing>);
            set({ 28, 29, 30 }, Entry<NewObjectList>);
            set({ 31 }, Entry<GetObjectClass>);
            set({ 33, 113 }, Entry<GetMethod>);
            set({ 94, 144 }, Entry<GetField>);
            set({ 32 }, Entry<IsInstance>);
            // Get<Type>Field, then GetStatic<Type>Field: Object, Boolean, Byte, Char, Short, Int, Long, Float, Double.
            const uint32_t field = AddFunction(Entry<FieldValue>);
            for (const uint32_t first : { 95u, 145u })
                for (uint32_t i = 0; i < 9; i++)
                    table[first + i] = field;
            // Call<Type>Method and CallStatic<Type>Method, each with "...", a va_list, then an array of jvalue.
            const uint32_t dots = AddFunction(Entry<CallDots>), list = AddFunction(Entry<CallList>),
                           values = AddFunction(Entry<CallValues>);
            for (const uint32_t first : { 34u, 114u })
                for (uint32_t i = 0; i < 10; i++)
                {
                    table[first + i * 3] = dots;
                    table[first + i * 3 + 1] = list;
                    table[first + i * 3 + 2] = values;
                }
            set({ 167 }, Entry<NewStringUtf>);
            set({ 164, 168 }, Entry<StringLength>);
            set({ 169 }, Entry<StringChars>);
            set({ 170 }, Entry<ReleaseStringChars>);
            set({ 171 }, Entry<ArrayLength>);
            set({ 173 }, Entry<ObjectElement>);
            set({ 175, 176 }, Entry<NewArray<1>>);
            set({ 177, 178 }, Entry<NewArray<2>>);
            set({ 179, 181 }, Entry<NewArray<4>>);
            set({ 180, 182 }, Entry<NewArray<8>>);
            set({ 183, 184, 185, 186, 187, 188, 189, 190, 222 }, Entry<ArrayElements>);
            set({ 199, 200 }, Entry<GetRegion<1>>);
            set({ 201, 202 }, Entry<GetRegion<2>>);
            set({ 203, 205 }, Entry<GetRegion<4>>);
            set({ 204, 206 }, Entry<GetRegion<8>>);
            set({ 207, 208 }, Entry<SetRegion<1>>);
            set({ 209, 210 }, Entry<SetRegion<2>>);
            set({ 211, 213 }, Entry<SetRegion<4>>);
            set({ 212, 214 }, Entry<SetRegion<8>>);
            set({ 215 }, Entry<RegisterNatives>);
            set({ 219 }, Entry<GetMachine>);
            set({ 229 }, Entry<NewDirectBuffer>);
            set({ 230 }, Entry<DirectBufferAddress>); // no third argument: r2 is whatever the caller left there
        });
        return environment;
    }

    uint32_t Class(const std::string& name) { return AddNamed("class", name); }
    uint32_t NewObject(const std::string& className) { return Add({ className, "" }); }
    uint32_t NewString(const std::string& text) { return Add({ "java/lang/String", text }); }
    uint32_t NewBuffer(uint32_t address, uint32_t size)
    {
        Object buffer{ "java/nio/ByteBuffer", "" };
        buffer.address = address;
        buffer.size = size;
        return Add(buffer);
    }
    std::string StringOf(uint32_t object) { return Get(object).text; }
    uint32_t ClassOf(uint32_t object) { return GetObjectClass(0, object); }
    void Answer(const std::string& method, Method answer)
    {
        std::lock_guard lock(g_mutex);
        g_answers[method] = std::move(answer);
    }
    uint32_t Native(const std::string& method)
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_natives.find(method);
        return it != g_natives.end() ? it->second : 0;
    }
}
