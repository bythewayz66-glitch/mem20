CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers -I src -I third_party -MMD -MP
LDFLAGS ?= -lassimp -lz
# H17 Alembic (v3.0 P13): real SDK vendored under third_party/alembic
# (Alembic 1.8.12 + HDF5 2.3.0 + Imath 3.2.3, built by vcpkg; see
# third_party/alembic/README.md). Static libs, so the deployed kiln
# needs no Alembic SDK installed on jnet1.
CXXFLAGS += -I third_party/alembic/include
LDFLAGS += third_party/alembic/lib/libAlembic.a third_party/alembic/lib/libImath-3_2.a third_party/alembic/lib/libhdf5.a third_party/alembic/lib/libaec.a third_party/alembic/lib/libsz.a -ldl
# v4.5 slice 7 wheel packaging: $ORIGIN rpath so a kiln shipped inside the
# Python wheel finds its bundled native libraries (assimp and friends)
# beside itself. --disable-new-dtags makes it DT_RPATH rather than
# DT_RUNPATH so the search also covers assimp's own dependencies (draco,
# minizip, pugixml) bundled beside the binary. Harmless in-tree, where no
# such libraries sit beside it and system loader paths apply as before.
LDFLAGS += -Wl,--disable-new-dtags -Wl,-rpath,'$$ORIGIN'
# v4.5 slice 6 neural backend: ONNX Runtime (MIT) is fetched into
# third_party/onnxruntime by tools/fetch_neural.py (gitignored, like
# the model weights in the cache dir). When present, the engine
# builds with KILNZ_NEURAL and real CPU inference; when absent it
# builds exactly as before and gen_neural_generate refuses by name.
# The rpath is $ORIGIN-relative so the deployed kiln finds the
# runtime beside itself without system installation.
ifneq ($(wildcard third_party/onnxruntime/include/onnxruntime_cxx_api.h),)
CXXFLAGS += -DKILNZ_NEURAL -I third_party/onnxruntime/include
LDFLAGS += -L third_party/onnxruntime/lib -lonnxruntime -Wl,-rpath,'$$ORIGIN/third_party/onnxruntime/lib'
endif
PREFIX ?= /usr/local

SRCS = \
  src/core/glibc_compat.cpp \
  src/scene/scene.cpp \
  src/scene/solid.cpp \
  src/scene/sketch.cpp \
  src/scene/nurbs.cpp \
  src/scene/texture.cpp \
  src/scene/unwrap.cpp \
  src/scene/retopo.cpp \
  src/scene/sculpt.cpp \
  src/scene/edit.cpp \
  src/scene/rig.cpp \
  src/scene/intent.cpp \
  src/scene/verify.cpp \
  src/scene/prov.cpp \
  src/scene/proto.cpp \
  src/scene/gen.cpp \
  src/scene/gate.cpp \
  src/scene/geo.cpp \
  src/scene/interop.cpp \
  src/scene/rigi.cpp \
  src/scene/mem.cpp \
  src/scene/ux.cpp \
  src/scene/genpipe.cpp \
  src/scene/neural.cpp \
  src/scene/beauty.cpp \
  src/scene/reflib.cpp \
  src/scene/lens.cpp \
  src/scene/refine.cpp \
  src/scene/uvflow.cpp \
  src/scene/transmission.cpp \
  src/scene/detail.cpp \
  src/scene/declared.cpp \
  src/scene/lineage.cpp \
  src/scene/deform.cpp \
  src/scene/cam.cpp \
  src/scene/stage.cpp \
  src/scene/neuraldepth.cpp \
  src/scene/groom.cpp \
  src/scene/cloth.cpp \
  src/scene/motion.cpp \
  src/scene/rigdomain.cpp \
  src/scene/simcache.cpp \
  src/scene/meshdomain.cpp \
  src/scene/curvedomain.cpp \
  src/scene/loft.cpp \
  src/scene/objectdomain.cpp \
  src/scene/nodedomain.cpp \
  src/scene/animdomain.cpp \
  src/scene/trackingdomain.cpp \
  src/scene/materialdomain.cpp \
  src/scene/seqdomain.cpp \
  src/scene/finaldomain.cpp \
  src/scene/world.cpp \
  src/scene/audio.cpp \
  src/scene/destruction.cpp \
  src/scene/vegetation.cpp \
  src/scene/architecture.cpp \
  src/scene/water.cpp \
  src/scene/teamwork.cpp \
  src/scene/capstone.cpp \
  src/scene/delivery.cpp \
  src/scene/agentops.cpp \
  src/scene/factory.cpp \
  src/scene/p8.cpp \
  src/scene/physics.cpp \
  src/scene/seq.cpp \
  src/scene/p15.cpp \
  src/scene/collab.cpp \
  src/scene/market.cpp \
  src/scene/mesh_ops.cpp \
  src/scene/modifier.cpp \
  src/scene/decimate_qem.cpp \
  src/scene/voxel.cpp \
  src/scene/anim.cpp \
  src/scene/nodegraph.cpp \
  src/scene/shader.cpp \
  src/scene/rig_ops.cpp \
  src/ops/ops.cpp \
  src/agent/agent.cpp \
  src/io/gltf.cpp \
  src/io/gltf_import.cpp \
  src/io/obj.cpp \
  src/io/fbx_import.cpp \
  src/io/fbx_export.cpp \
  src/render/software.cpp \
  src/render/pathtrace.cpp \
  src/render/post.cpp \
  src/rpc/rpc.cpp \
  src/app.cpp \
  src/main.cpp

OBJS = $(SRCS:.cpp=.o)
DEPS = $(OBJS:.o=.d)
BIN = kiln

.PHONY: all clean install demo rpc

all: $(BIN)

$(BIN): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LDFLAGS)

src/%.o: src/%.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(DEPS) $(BIN)

# Header dependencies: touching a .hpp recompiles everything that includes it.
-include $(DEPS)

install: $(BIN)
	install -d $(PREFIX)/bin
	install -m 755 $(BIN) $(PREFIX)/bin/kiln

# `make rpc` drives the JSON-RPC stdio mode end to end: ops in, structured
# results out, then a clean shutdown.
rpc: $(BIN)
	printf '%s\n' \
	  '{"jsonrpc":"2.0","id":1,"method":"op","params":{"op":"create","primitive":"cube","name":"Box"}}' \
	  '{"jsonrpc":"2.0","id":2,"method":"describe"}' \
	  '{"jsonrpc":"2.0","id":3,"method":"shutdown"}' \
	  | ./$(BIN) --rpc

demo: $(BIN)
	./$(BIN) --headless --preview examples/demo.png --export examples/demo.glb \
	  "add a red cube" \
	  "create plane Ground size 12 1 12" \
	  "color Ground gray" \
	  "create sphere Ball size 0.7 0.7 0.7 at 1.6 0.35 0.2" \
	  "color Ball gold" \
	  "lookat 5.2 3.2 6.4  0 0.4 0"
