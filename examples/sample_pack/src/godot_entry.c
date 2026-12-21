/* WaveGraph SDK sample pack: the Godot side, without godot-cpp.
 * SPDX-License-Identifier: Apache-2.0
 *
 * WaveGraph finds packs in Godot through Engine singletons named
 * "WaveGraphPack*" with a method `int get_wavegraph_pack()` that returns the
 * WGPack's address (docs/sdk.md). This file registers that singleton using
 * only Godot's C GDExtension interface (third_party/gdextension), so the pack
 * library needs no godot-cpp build and the same binary loads in Godot,
 * WaveGraph Studio and wgtool.
 *
 * The entry symbol (wavegraph_sample_pack_init) is named in
 * pack/wavegraph_sample_pack.gdextension. Requires Godot 4.7 or later.
 */

#include "gdextension_interface.h"
#include "wavegraph_sdk.h"

#include <stdint.h>
#include <string.h>

extern const WGPack sample_pack;

#define SINGLETON_NAME "WaveGraphPackSample"
#define CLASS_NAME "WaveGraphSamplePack"
/* Method hashes from Godot's extension_api.json (stable across 4.x). */
#define HASH_ENGINE_REGISTER_SINGLETON 965313290
#define HASH_ENGINE_UNREGISTER_SINGLETON 3304788590

#if defined(_WIN32)
#define SAMPLE_EXPORT __declspec(dllexport)
#else
#define SAMPLE_EXPORT __attribute__((visibility("default")))
#endif

/* StringName and String are one pointer in Godot; 16 bytes leaves room. */
typedef struct {
	uint64_t opaque[2];
} Opaque;

static struct {
	GDExtensionClassLibraryPtr library;
	GDExtensionInterfaceStringNameNewWithUtf8Chars string_name_new;
	GDExtensionInterfaceStringNewWithUtf8Chars string_new;
	GDExtensionInterfaceClassdbRegisterExtensionClass6 register_class;
	GDExtensionInterfaceClassdbRegisterExtensionClassMethod register_method;
	GDExtensionInterfaceClassdbUnregisterExtensionClass unregister_class;
	GDExtensionInterfaceClassdbConstructObject3 construct_object;
	GDExtensionInterfaceObjectSetInstance set_instance;
	GDExtensionInterfaceObjectDestroy object_destroy;
	GDExtensionInterfaceGlobalGetSingleton get_singleton;
	GDExtensionInterfaceClassdbGetMethodBind get_method_bind;
	GDExtensionInterfaceObjectMethodBindPtrcall ptrcall;
	GDExtensionVariantFromTypeConstructorFunc variant_from_int;
	GDExtensionPtrDestructor destroy_string_name;
	GDExtensionPtrDestructor destroy_string;
	Opaque sn_class, sn_parent, sn_method, sn_singleton, sn_engine, sn_register, sn_unregister, sn_empty;
	Opaque str_empty;
	GDExtensionObjectPtr singleton;
	int instance_marker;
	int registered;
} g;

static GDExtensionObjectPtr create_instance(void *p_userdata, GDExtensionBool p_notify) {
	(void)p_userdata;
	(void)p_notify;
	GDExtensionObjectPtr obj = g.construct_object(&g.sn_parent);
	g.set_instance(obj, &g.sn_class, &g.instance_marker);
	return obj;
}

static void free_instance(void *p_userdata, GDExtensionClassInstancePtr p_instance) {
	(void)p_userdata;
	(void)p_instance; /* nothing allocated per instance */
}

static int64_t pack_address(void) {
	return (int64_t)(intptr_t)&sample_pack;
}

static void method_call(void *p_userdata, GDExtensionClassInstancePtr p_instance, const GDExtensionConstVariantPtr *p_args,
		GDExtensionInt p_count, GDExtensionVariantPtr r_return, GDExtensionCallError *r_error) {
	(void)p_userdata;
	(void)p_instance;
	(void)p_args;
	if (p_count != 0) {
		r_error->error = GDEXTENSION_CALL_ERROR_TOO_MANY_ARGUMENTS;
		r_error->argument = 0;
		r_error->expected = 0;
		return;
	}
	int64_t address = pack_address();
	g.variant_from_int(r_return, &address);
	r_error->error = GDEXTENSION_CALL_OK;
}

static void method_ptrcall(void *p_userdata, GDExtensionClassInstancePtr p_instance, const GDExtensionConstTypePtr *p_args, GDExtensionTypePtr r_ret) {
	(void)p_userdata;
	(void)p_instance;
	(void)p_args;
	*(int64_t *)r_ret = pack_address();
}

static void initialize(void *p_userdata, GDExtensionInitializationLevel p_level) {
	(void)p_userdata;
	if (p_level != GDEXTENSION_INITIALIZATION_SCENE) {
		return;
	}
	g.string_name_new(&g.sn_class, CLASS_NAME);
	g.string_name_new(&g.sn_parent, "Object");
	g.string_name_new(&g.sn_method, "get_wavegraph_pack");
	g.string_name_new(&g.sn_singleton, SINGLETON_NAME);
	g.string_name_new(&g.sn_engine, "Engine");
	g.string_name_new(&g.sn_register, "register_singleton");
	g.string_name_new(&g.sn_unregister, "unregister_singleton");
	g.string_name_new(&g.sn_empty, "");
	g.string_new(&g.str_empty, "");

	GDExtensionClassCreationInfo6 info;
	memset(&info, 0, sizeof(info));
	info.is_exposed = 1;
	info.create_instance_func = create_instance;
	info.free_instance_func = free_instance;
	g.register_class(g.library, &g.sn_class, &g.sn_parent, &info);

	GDExtensionPropertyInfo ret;
	memset(&ret, 0, sizeof(ret));
	ret.type = GDEXTENSION_VARIANT_TYPE_INT;
	ret.name = &g.sn_empty;
	ret.class_name = &g.sn_empty;
	ret.hint_string = &g.str_empty;
	ret.usage = 6; /* PROPERTY_USAGE_DEFAULT */
	GDExtensionClassMethodInfo method;
	memset(&method, 0, sizeof(method));
	method.name = &g.sn_method;
	method.call_func = method_call;
	method.ptrcall_func = method_ptrcall;
	method.method_flags = GDEXTENSION_METHOD_FLAG_NORMAL | GDEXTENSION_METHOD_FLAG_CONST;
	method.has_return_value = 1;
	method.return_value_info = &ret;
	method.return_value_metadata = GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_INT64;
	g.register_method(g.library, &g.sn_class, &method);

	g.singleton = create_instance(NULL, 1);
	GDExtensionObjectPtr engine = g.get_singleton(&g.sn_engine);
	GDExtensionMethodBindPtr bind = g.get_method_bind(&g.sn_engine, &g.sn_register, HASH_ENGINE_REGISTER_SINGLETON);
	if (engine && bind) {
		GDExtensionConstTypePtr args[2] = { &g.sn_singleton, &g.singleton };
		g.ptrcall(bind, engine, args, NULL);
		g.registered = 1;
	}
}

static void deinitialize(void *p_userdata, GDExtensionInitializationLevel p_level) {
	(void)p_userdata;
	if (p_level != GDEXTENSION_INITIALIZATION_SCENE) {
		return;
	}
	if (g.registered) {
		GDExtensionObjectPtr engine = g.get_singleton(&g.sn_engine);
		GDExtensionMethodBindPtr bind = g.get_method_bind(&g.sn_engine, &g.sn_unregister, HASH_ENGINE_UNREGISTER_SINGLETON);
		if (engine && bind) {
			GDExtensionConstTypePtr args[1] = { &g.sn_singleton };
			g.ptrcall(bind, engine, args, NULL);
		}
		g.registered = 0;
	}
	if (g.singleton) {
		g.object_destroy(g.singleton);
		g.singleton = NULL;
	}
	g.unregister_class(g.library, &g.sn_class);
	Opaque *names[] = { &g.sn_class, &g.sn_parent, &g.sn_method, &g.sn_singleton, &g.sn_engine, &g.sn_register, &g.sn_unregister, &g.sn_empty };
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		g.destroy_string_name(names[i]);
	}
	g.destroy_string(&g.str_empty);
}

SAMPLE_EXPORT GDExtensionBool wavegraph_sample_pack_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library,
		GDExtensionInitialization *r_initialization) {
	g.library = p_library;
#define WG_PROC(p_field, p_type, p_name) g.p_field = (p_type)p_get_proc_address(p_name)
	WG_PROC(string_name_new, GDExtensionInterfaceStringNameNewWithUtf8Chars, "string_name_new_with_utf8_chars");
	WG_PROC(string_new, GDExtensionInterfaceStringNewWithUtf8Chars, "string_new_with_utf8_chars");
	WG_PROC(register_class, GDExtensionInterfaceClassdbRegisterExtensionClass6, "classdb_register_extension_class6");
	WG_PROC(register_method, GDExtensionInterfaceClassdbRegisterExtensionClassMethod, "classdb_register_extension_class_method");
	WG_PROC(unregister_class, GDExtensionInterfaceClassdbUnregisterExtensionClass, "classdb_unregister_extension_class");
	WG_PROC(construct_object, GDExtensionInterfaceClassdbConstructObject3, "classdb_construct_object3");
	WG_PROC(set_instance, GDExtensionInterfaceObjectSetInstance, "object_set_instance");
	WG_PROC(object_destroy, GDExtensionInterfaceObjectDestroy, "object_destroy");
	WG_PROC(get_singleton, GDExtensionInterfaceGlobalGetSingleton, "global_get_singleton");
	WG_PROC(get_method_bind, GDExtensionInterfaceClassdbGetMethodBind, "classdb_get_method_bind");
	WG_PROC(ptrcall, GDExtensionInterfaceObjectMethodBindPtrcall, "object_method_bind_ptrcall");
#undef WG_PROC
	GDExtensionInterfaceGetVariantFromTypeConstructor from_type = (GDExtensionInterfaceGetVariantFromTypeConstructor)p_get_proc_address("get_variant_from_type_constructor");
	GDExtensionInterfaceVariantGetPtrDestructor destructor = (GDExtensionInterfaceVariantGetPtrDestructor)p_get_proc_address("variant_get_ptr_destructor");
	if (!g.string_name_new || !g.string_new || !g.register_class || !g.register_method || !g.unregister_class || !g.construct_object || !g.set_instance ||
			!g.object_destroy || !g.get_singleton || !g.get_method_bind || !g.ptrcall || !from_type || !destructor) {
		return 0; /* an older Godot: needs 4.7 or later */
	}
	g.variant_from_int = from_type(GDEXTENSION_VARIANT_TYPE_INT);
	g.destroy_string_name = destructor(GDEXTENSION_VARIANT_TYPE_STRING_NAME);
	g.destroy_string = destructor(GDEXTENSION_VARIANT_TYPE_STRING);
	r_initialization->minimum_initialization_level = GDEXTENSION_INITIALIZATION_SCENE;
	r_initialization->userdata = NULL;
	r_initialization->initialize = initialize;
	r_initialization->deinitialize = deinitialize;
	return 1;
}
