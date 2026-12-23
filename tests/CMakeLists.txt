function(hem_test_exe name)
  add_executable(${name} ${ARGN})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
  target_link_libraries(${name} PRIVATE hem_core)
  if(UNIX)
    target_link_libraries(${name} PRIVATE m)
  endif()
  hem_set_warnings(${name})
endfunction()

# ---------------------------------------------------------------- unit (CPU only)
hem_test_exe(test_core unit/test_core.c)
hem_test_exe(test_scene unit/test_scene.c)
add_test(NAME unit.core COMMAND test_core)
add_test(NAME unit.scene COMMAND test_scene ${CMAKE_SOURCE_DIR}/examples)
hem_test_exe(test_checks unit/test_checks.c)
add_test(NAME unit.checks COMMAND test_checks ${CMAKE_SOURCE_DIR}/examples)
hem_test_exe(test_slice_image unit/test_slice_image.c)
add_test(NAME unit.slice_image COMMAND test_slice_image)
# colour maps and categorical colours under colour-vision deficiency (Machado et al. 2009)
hem_test_exe(test_colormap_cvd unit/test_colormap_cvd.c)
add_test(NAME unit.colormap_cvd COMMAND test_colormap_cvd)
hem_test_exe(test_photons unit/test_photons.c)
add_test(NAME unit.photons COMMAND test_photons ${CMAKE_BINARY_DIR})
hem_test_exe(test_si_units unit/test_si_units.c)
add_test(NAME unit.si_units COMMAND test_si_units)
hem_test_exe(test_parse_num unit/test_parse_num.c)
add_test(NAME unit.parse_num COMMAND test_parse_num)
hem_test_exe(test_volume_map unit/test_volume_map.c)
add_test(NAME unit.volume_map COMMAND test_volume_map)
hem_test_exe(test_scroll_input unit/test_scroll_input.c)
add_test(NAME unit.scroll_input COMMAND test_scroll_input)
hem_test_exe(test_click_queue unit/test_click_queue.c)
add_test(NAME unit.click_queue COMMAND test_click_queue)
hem_test_exe(test_options unit/test_options.c)
target_link_libraries(test_options PRIVATE hem_cjson)
add_test(NAME unit.options COMMAND test_options)
hem_test_exe(test_contrast unit/test_contrast.c ${CMAKE_SOURCE_DIR}/src/app/glass_tint.c)
add_test(NAME unit.contrast COMMAND test_contrast)
# the welcome screen's background: the page's text at 4.5:1 over every frame, no flashing
hem_test_exe(test_welcome_bg unit/test_welcome_bg.c ${CMAKE_SOURCE_DIR}/src/app/welcome_bg.c
             ${CMAKE_SOURCE_DIR}/src/app/glass_tint.c)
add_test(NAME unit.welcome_bg COMMAND test_welcome_bg)
hem_test_exe(test_ui_scale unit/test_ui_scale.c ${CMAKE_SOURCE_DIR}/src/app/ui_scale.c)
add_test(NAME unit.ui_scale COMMAND test_ui_scale)
# the 3D view's camera: axis views from both sides, perspective and orthographic against the
# picking rays, the navigation gizmo's layout and hit test, the grid's spacing
hem_test_exe(test_cam3d unit/test_cam3d.c ${CMAKE_SOURCE_DIR}/src/app/cam3d.c)
add_test(NAME unit.cam3d COMMAND test_cam3d)
# the Probes plot's columns: unbroken traces at every width (1x, 2x, full screen)
hem_test_exe(test_plot_cols unit/test_plot_cols.c ${CMAKE_SOURCE_DIR}/src/app/plot_cols.c)
add_test(NAME unit.plot_cols COMMAND test_plot_cols)
# the HARCORP wordmark's sizing: never under its least height, padding shrinks first
hem_test_exe(test_brand_fit unit/test_brand_fit.c ${CMAKE_SOURCE_DIR}/src/app/brand_fit.c)
add_test(NAME unit.brand_fit COMMAND test_brand_fit)
# accessibility checks without a window (focus ring, target size, order, interface size)
hem_test_exe(test_a11y unit/test_a11y.c ${CMAKE_SOURCE_DIR}/src/app/a11y.c
             ${CMAKE_SOURCE_DIR}/src/app/prefs.c ${CMAKE_SOURCE_DIR}/src/platform/paths.c)
add_test(NAME unit.a11y COMMAND test_a11y)
# the screen-reader tree: roles, names, ids, focus order, live updates, actions, and the
# AccessKit update when the app is built with it
hem_test_exe(test_a11y_tree unit/test_a11y_tree.c ${CMAKE_SOURCE_DIR}/src/app/a11y_tree.c
             ${CMAKE_SOURCE_DIR}/src/app/a11y_ak.c)
if(TARGET hem_accesskit)
  target_link_libraries(test_a11y_tree PRIVATE hem_accesskit)
  hem_accesskit_copy(test_a11y_tree)
endif()
add_test(NAME unit.a11y_tree COMMAND test_a11y_tree)
# the same tree as JSON for agents (MCP app_ui_tree): ids, filters, caps and paging, changes
# since a revision, roots, secrets and long text
hem_test_exe(test_a11y_json unit/test_a11y_json.c ${CMAKE_SOURCE_DIR}/src/app/a11y_json.c
             ${CMAKE_SOURCE_DIR}/src/app/a11y_tree.c)
target_link_libraries(test_a11y_json PRIVATE hem_cjson)
add_test(NAME unit.a11y_json COMMAND test_a11y_json)
hem_test_exe(test_fft unit/test_fft.c)
if(APPLE AND HEM_ACCELERATE)
  target_compile_definitions(test_fft PRIVATE HEM_EXPECT_ACCELERATE)
endif()
add_test(NAME unit.fft COMMAND test_fft)
add_test(NAME bench.fft COMMAND test_fft bench)
set_tests_properties(bench.fft PROPERTIES LABELS "bench")
hem_test_exe(test_nf2ff unit/test_nf2ff.c)
add_test(NAME unit.nf2ff COMMAND test_nf2ff)
add_test(NAME bench.nf2ff COMMAND test_nf2ff bench)
set_tests_properties(bench.nf2ff PROPERTIES LABELS "bench")
hem_test_exe(test_dft_decim unit/test_dft_decim.c)
add_test(NAME unit.dft_decim COMMAND test_dft_decim)
hem_test_exe(test_decomp unit/test_decomp.c)
add_test(NAME unit.decomp COMMAND test_decomp ${CMAKE_SOURCE_DIR}/examples)
hem_test_exe(test_numerics unit/test_numerics.c)
add_test(NAME unit.numerics COMMAND test_numerics)
# heat conduction on the CPU reference: erfc slab, steady 3D, contact resistance, radiation,
# energy budget, checkpoints, the environment and entities (validation, label unit)
hem_test_exe(test_heat unit/test_heat.c)
target_link_libraries(test_heat PRIVATE hem_cjson)
add_test(NAME unit.heat COMMAND test_heat ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.heat PROPERTIES LABELS "unit;validation" TIMEOUT 900)
# linear acoustics on the CPU reference: free field, room modes, impedance walls, a Helmholtz
# resonator, relaxation and ISO 9613, Mars, the energy budget, checkpoints, heat -> acoustics
hem_test_exe(test_acoustics unit/test_acoustics.c)
target_link_libraries(test_acoustics PRIVATE hem_cjson)
add_test(NAME unit.acoustics COMMAND test_acoustics ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.acoustics PROPERTIES LABELS "unit;validation" TIMEOUT 900)
# fluid flow (lattice Boltzmann) on the CPU reference: Poiseuille, Couette, Bouzidi walls, an
# inlet and outlet, forces and the energy budget, mass conservation, the lid-driven cavity
# against Ghia et al., checkpoints, set-up refusals, gas transport properties
hem_test_exe(test_fluid unit/test_fluid.c)
target_link_libraries(test_fluid PRIVATE hem_cjson)
add_test(NAME unit.fluid COMMAND test_fluid ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.fluid PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# the projection solver: the masked multigrid Poisson solve (order), Poiseuille (order), the
# cavity against Ghia with its grid convergence index and against the lattice Boltzmann solver
hem_test_exe(test_fluid_proj unit/test_fluid_proj.c)
target_link_libraries(test_fluid_proj PRIVATE hem_cjson)
add_test(NAME unit.fluid_proj COMMAND test_fluid_proj)
set_tests_properties(unit.fluid_proj PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# the projection solver with heat, buoyancy and scalars: Couette, conduction, a puff, sources,
# natural convection (de Vahl Davis) and its lattice Boltzmann cross-check, conjugate heat
# transfer, a cylinder at Re 100, checkpoints
hem_test_exe(test_fluid_proj_heat unit/test_fluid_proj_heat.c)
target_link_libraries(test_fluid_proj_heat PRIVATE hem_cjson)
add_test(NAME unit.fluid_proj_heat COMMAND test_fluid_proj_heat basic)
add_test(NAME unit.fluid_proj_convection COMMAND test_fluid_proj_heat convection)
add_test(NAME unit.fluid_proj_cylinder COMMAND test_fluid_proj_heat cylinder)
set_tests_properties(unit.fluid_proj_heat unit.fluid_proj_convection unit.fluid_proj_cylinder
                     PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# the compressible solver: Sod's shock tube against the exact Riemann solution, orders of
# accuracy, the speed of sound, Couette flow, conservation, checkpoints
hem_test_exe(test_fluid_comp unit/test_fluid_comp.c)
target_link_libraries(test_fluid_comp PRIVATE hem_cjson)
add_test(NAME unit.fluid_comp COMMAND test_fluid_comp)
set_tests_properties(unit.fluid_comp PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# heat and scalars in the fluid module: conduction, a puff in a stream, sources, natural
# convection against de Vahl Davis (on Earth and on Mars), the onset of Rayleigh-Benard
# convection, and a heat module coupled to the flow (conjugate heat transfer)
hem_test_exe(test_fluid_thermal unit/test_fluid_thermal.c)
target_link_libraries(test_fluid_thermal PRIVATE hem_cjson)
add_test(NAME unit.fluid_thermal COMMAND test_fluid_thermal ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.fluid_thermal PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# elastodynamics on the CPU reference: constant Q, plane P waves, Lamb's problem against the
# wavenumber integral, energy conservation and budget, checkpoints, refusals
hem_test_exe(test_struct_wave unit/test_struct_wave.c)
target_link_libraries(test_struct_wave PRIVATE hem_cjson)
add_test(NAME unit.struct_wave COMMAND test_struct_wave ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.struct_wave PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# statics, thermal stress and modes on the CPU reference: the element, uniaxial stress, a
# cantilever (Timoshenko), self-weight, thermal expansion of a bar, heat -> struct, the energy
# bookkeeping, clamped plate modes (Leissa), free-body modes, checkpoints
hem_test_exe(test_struct_static unit/test_struct_static.c)
target_link_libraries(test_struct_static PRIVATE hem_cjson)
add_test(NAME unit.struct_static COMMAND test_struct_static ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.struct_static PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# the app's Structures view: its model (quantities, plane, magnification, the mode shown
# through the document and the undo history) on the example scenes it is shown with
hem_test_exe(test_struct_view unit/test_struct_view.c ${CMAKE_SOURCE_DIR}/src/app/struct_model.c
             ${CMAKE_SOURCE_DIR}/src/app/inspect.c ${CMAKE_SOURCE_DIR}/src/app/history.c)
target_link_libraries(test_struct_view PRIVATE hem_cjson)
add_test(NAME unit.struct_view COMMAND test_struct_view ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.struct_view PROPERTIES LABELS "unit" TIMEOUT 600)
# rigid bodies: mass properties, a projectile, hinged and ball-jointed pendulums against the
# elliptic integral, a double pendulum, free tops (Dzhanibekov), bounces, friction, a resting
# stack, colliding spheres, a coupled force density, checkpoints, refusals
hem_test_exe(test_rigid unit/test_rigid.c)
target_link_libraries(test_rigid PRIVATE hem_cjson)
add_test(NAME unit.rigid COMMAND test_rigid ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.rigid PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# particles (lagrangian): a projectile and a tracer in solid-body rotation against the exact
# solutions, the radix sort and cell ranges, Philox words, budgets, reflecting and periodic
# faces, determinism, checkpoints bit for bit, refusals, lagrangian.setup, tracers in a cavity
hem_test_exe(test_lagrangian unit/test_lagrangian.c)
target_link_libraries(test_lagrangian PRIVATE hem_cjson)
add_test(NAME unit.lagrangian COMMAND test_lagrangian ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.lagrangian PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# the material point method (lagrangian method mpm): the SVD, an elastic column against the
# exact period and static sag, granular column collapse against the scaling laws of Lube et al.
# 2005 at a = 0.5 and 3, exact mass, snow, checkpoints bit for bit, refusals; every pull
# request; nightly also the elastic column on a grid twice as fine
hem_test_exe(test_mpm unit/test_mpm.c)
target_link_libraries(test_mpm PRIVATE hem_cjson)
add_test(NAME unit.mpm COMMAND test_mpm)
set_tests_properties(unit.mpm PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
add_test(NAME unit.mpm_full COMMAND test_mpm --full)
set_tests_properties(unit.mpm_full PROPERTIES LABELS "nightly;validation" TIMEOUT 3600)
# SPH (method sph): the Wendland C2 kernel, the lattice fill, the hydrostatic pressure of a still
# tank, the dam break of Martin and Moyce (1952) by FSV, summation density, checkpoints
hem_test_exe(test_lagrangian_sph unit/test_lagrangian_sph.c)
target_link_libraries(test_lagrangian_sph PRIVATE hem_cjson hem_validation)
add_test(NAME unit.lagrangian_sph COMMAND test_lagrangian_sph)
set_tests_properties(unit.lagrangian_sph PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
# grains (dem): normal impacts against the Hertz contact time and the restitution, a sphere on
# an incline against the sliding, rolling and rolling-resistance thresholds, settling in a
# liquid, the energy budget, momentum, checkpoints, refusals, a coarse ISO 4324 pile; nightly:
# the fuller pile against the measured angle of repose of glass beads
hem_test_exe(test_dem unit/test_dem.c)
target_link_libraries(test_dem PRIVATE hem_cjson)
add_test(NAME unit.dem COMMAND test_dem)
set_tests_properties(unit.dem PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
add_test(NAME nightly.dem_pile COMMAND test_dem --pile-full)
set_tests_properties(nightly.dem_pile PROPERTIES LABELS "nightly;validation" TIMEOUT 3600)
# Monte Carlo collisions: the unscattered fraction, elastic cooling at a constant collision
# frequency, inelastic thresholds, charge exchange to the gas temperature, the LXCat reader
hem_test_exe(test_mcc unit/test_mcc.c)
add_test(NAME unit.mcc COMMAND test_mcc)
set_tests_properties(unit.mcc PROPERTIES LABELS "unit;validation" TIMEOUT 1800)
hem_test_exe(test_see unit/test_see.c)
add_test(NAME unit.see COMMAND test_see)
set_tests_properties(unit.see PROPERTIES LABELS "unit;validation" TIMEOUT 600)
# room acoustics (ISO 3382-1), auralisation, and a reverberant room against Sabine and Eyring
hem_test_exe(test_acoustics_room unit/test_acoustics_room.c)
target_link_libraries(test_acoustics_room PRIVATE hem_cjson)
add_test(NAME unit.acoustics_room COMMAND test_acoustics_room)
set_tests_properties(unit.acoustics_room PROPERTIES LABELS "unit;validation" TIMEOUT 900)
# electromagnetics -> heat -> electromagnetics: microwave heating of a lossy slab against the
# transfer-matrix solution, and the quasi-static loop with temperature-dependent materials
hem_test_exe(test_heat_em unit/test_heat_em.c)
target_link_libraries(test_heat_em PRIVATE hem_cjson)
add_test(NAME unit.heat_em COMMAND test_heat_em)
set_tests_properties(unit.heat_em PROPERTIES LABELS "unit;validation" TIMEOUT 1200)
# E^2 time sums (the cycle-averaged loss of the electromagnetics module) on the CPU
hem_test_exe(test_e2_sums unit/test_e2_sums.c)
add_test(NAME unit.e2_sums COMMAND test_e2_sums)
set_tests_properties(unit.e2_sums PROPERTIES LABELS "unit" TIMEOUT 300)
# thermodynamics: IAPWS-IF97 against its verification tables, Peng-Robinson, moist air
# the V&V report: FSV and GCI metrics, checks, the report writer (docs/validation.md)
hem_test_exe(test_vv unit/test_vv.c)
target_link_libraries(test_vv PRIVATE hem_validation hem_cjson)
add_test(NAME unit.vv COMMAND test_vv ${CMAKE_BINARY_DIR})
set_tests_properties(unit.vv PROPERTIES LABELS "unit" TIMEOUT 300)
# hem-cli validate at the quick level: the cases that take seconds, and the report
add_test(NAME unit.cli_validate_quick COMMAND hem-cli validate --quick --verbose
         --report ${CMAKE_BINARY_DIR}/validation-quick)
set_tests_properties(unit.cli_validate_quick PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_thermo unit/test_thermo.c)
add_test(NAME unit.thermo COMMAND test_thermo)
set_tests_properties(unit.thermo PROPERTIES LABELS "unit;validation" TIMEOUT 300)
hem_test_exe(test_world unit/test_world.c)
add_test(NAME unit.world COMMAND test_world)
hem_test_exe(test_field_catalogue unit/test_field_catalogue.c)
add_test(NAME unit.field_catalogue COMMAND test_field_catalogue)
hem_test_exe(test_energy_budget unit/test_energy_budget.c)
add_test(NAME unit.energy_budget COMMAND test_energy_budget)
set_tests_properties(unit.energy_budget PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_validity unit/test_validity.c)
add_test(NAME unit.validity COMMAND test_validity)
set_tests_properties(unit.validity PROPERTIES LABELS "unit" TIMEOUT 600)
set_tests_properties(unit.field_catalogue PROPERTIES LABELS "unit" TIMEOUT 300)
hem_test_exe(test_frames unit/test_frames.c)
add_test(NAME unit.frames COMMAND test_frames)
hem_test_exe(test_world_options unit/test_world_options.c)
target_link_libraries(test_world_options PRIVATE hem_cjson)
add_test(NAME unit.world_options COMMAND test_world_options)
hem_test_exe(test_doc_ids unit/test_doc_ids.c)
target_link_libraries(test_doc_ids PRIVATE hem_cjson)
add_test(NAME unit.doc_ids COMMAND test_doc_ids ${CMAKE_SOURCE_DIR}/examples)
hem_test_exe(test_doc unit/test_doc.c)
target_link_libraries(test_doc PRIVATE hem_cjson)
add_test(NAME unit.doc COMMAND test_doc)
hem_test_exe(test_graph unit/test_graph.c)
target_link_libraries(test_graph PRIVATE hem_cjson)
add_test(NAME unit.graph COMMAND test_graph)
hem_test_exe(test_cad_expr unit/test_cad_expr.c)
add_test(NAME unit.cad_expr COMMAND test_cad_expr)
hem_test_exe(test_entity unit/test_entity.c)
target_link_libraries(test_entity PRIVATE hem_cjson)
add_test(NAME unit.entity COMMAND test_entity)
hem_test_exe(test_cad_snap unit/test_cad_snap.c)
add_test(NAME unit.cad_snap COMMAND test_cad_snap)
hem_test_exe(test_cad_predicates unit/test_cad_predicates.c)
add_test(NAME unit.cad_predicates COMMAND test_cad_predicates)
hem_test_exe(test_cad_sdf unit/test_cad_sdf.c)
add_test(NAME unit.cad_sdf COMMAND test_cad_sdf)
hem_test_exe(test_cad_sdf_program unit/test_cad_sdf_program.c)
add_test(NAME unit.cad_sdf_program COMMAND test_cad_sdf_program)
hem_test_exe(test_cad_curves unit/test_cad_curves.c)
add_test(NAME unit.cad_curves COMMAND test_cad_curves)
hem_test_exe(test_cad_solver unit/test_cad_solver.c)
add_test(NAME unit.cad_solver COMMAND test_cad_solver)
hem_test_exe(test_cad_edit unit/test_cad_edit.c)
add_test(NAME unit.cad_edit COMMAND test_cad_edit)
# the .hem container: SHA-256 vectors, round trips, safe replacement, damaged and newer files
hem_test_exe(test_hemfile unit/test_hemfile.c)
target_link_libraries(test_hemfile PRIVATE hem_cjson hem_zstd)
add_test(NAME unit.hemfile COMMAND test_hemfile ${CMAKE_BINARY_DIR})
# projects: round trips, settings and layout checked by their option sets, the MCP tools
hem_test_exe(test_project unit/test_project.c)
target_link_libraries(test_project PRIVATE hem_mcp hem_cjson)
add_test(NAME unit.project COMMAND test_project ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/examples)
# mesh files a document may name (scene/mesh_gate.h): its folder only, unless allowed
hem_test_exe(test_mesh_gate unit/test_mesh_gate.c)
target_link_libraries(test_mesh_gate PRIVATE hem_mcp hem_cjson)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/mesh-gate-test)
add_test(NAME unit.mesh_gate COMMAND test_mesh_gate ${CMAKE_BINARY_DIR}/mesh-gate-test
                                     ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.mesh_gate PROPERTIES LABELS "unit" TIMEOUT 120)
set_tests_properties(unit.project PROPERTIES FIXTURES_SETUP project_recording)
# hem-cli replays a project's recording as pictures and values (the project unit.project leaves)
add_test(NAME unit.cli_export_recording
         COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:hem-cli>
                 -DIN=${CMAKE_BINARY_DIR}/test_project_rec.hem
                 -DOUT=${CMAKE_BINARY_DIR}/cli_recording
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_export_recording.cmake)
set_tests_properties(unit.cli_export_recording PROPERTIES LABELS "unit" TIMEOUT 120
                     FIXTURES_REQUIRED project_recording)
if(TARGET hem_nuklear)
  # the app writes and reads every project setting its option sets describe
  hem_test_exe(test_project_app unit/test_project_app.c
               ${CMAKE_SOURCE_DIR}/src/app/project_state.c)
  target_link_libraries(test_project_app PRIVATE hem_nuklear glfw hem_cjson)
  add_test(NAME unit.project_app COMMAND test_project_app)
  set_tests_properties(unit.project_app PROPERTIES LABELS "unit" TIMEOUT 60)
endif()
# resume bit for bit through a project file: every engine and world module, on the CPU
# (unit.resume) and the GPU (gpu.resume); and through hem-cli (unit.cli_resume)
hem_test_exe(test_resume unit/test_resume.c)
target_link_libraries(test_resume PRIVATE hem_cjson)
add_test(NAME unit.resume COMMAND test_resume ${CMAKE_SOURCE_DIR}/examples ${CMAKE_BINARY_DIR})
set_tests_properties(unit.resume PROPERTIES LABELS "unit" TIMEOUT 900)
add_test(NAME gpu.resume COMMAND test_resume ${CMAKE_SOURCE_DIR}/examples ${CMAKE_BINARY_DIR} gpu)
# software GPUs on CI runners take most of half an hour for every world module
set_tests_properties(gpu.resume PROPERTIES LABELS "gpu" TIMEOUT 2700)
add_test(NAME unit.cli_resume
         COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:hem-cli>
                 -DEXAMPLES=${CMAKE_SOURCE_DIR}/examples -DOUT=${CMAKE_BINARY_DIR}/cli_resume
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_resume.cmake)
set_tests_properties(unit.cli_resume PROPERTIES LABELS "unit" TIMEOUT 600)
# hem-cli records a plane while a run goes on, into the project it saves
add_test(NAME unit.cli_record
         COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:hem-cli>
                 -DEXAMPLES=${CMAKE_SOURCE_DIR}/examples -DOUT=${CMAKE_BINARY_DIR}/cli_record
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_record.cmake)
set_tests_properties(unit.cli_record PROPERTIES LABELS "unit" TIMEOUT 300)
# crash recovery: which autosaved projects a start offers to recover
hem_test_exe(test_recovery unit/test_recovery.c ${CMAKE_SOURCE_DIR}/src/app/recovery.c
             ${CMAKE_SOURCE_DIR}/src/platform/paths.c)
add_test(NAME unit.recovery COMMAND ${CMAKE_COMMAND} -E env --
         $<TARGET_FILE:test_recovery> ${CMAKE_BINARY_DIR}/recovery-test)
set_tests_properties(unit.recovery PROPERTIES LABELS "unit" TIMEOUT 60)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/recovery-test)
hem_test_exe(test_checkpoint unit/test_checkpoint.c)
add_test(NAME unit.checkpoint COMMAND test_checkpoint ${CMAKE_BINARY_DIR})
hem_test_exe(test_scene_v2 unit/test_scene_v2.c)
target_link_libraries(test_scene_v2 PRIVATE hem_cjson)
add_test(NAME unit.scene_v2 COMMAND test_scene_v2 ${CMAKE_SOURCE_DIR}/examples)
hem_test_exe(test_scale unit/test_scale.c)
add_test(NAME unit.scale COMMAND test_scale)
hem_test_exe(test_review unit/test_review.c)
add_test(NAME unit.review COMMAND test_review)
hem_test_exe(test_robust unit/test_robust.c)
add_test(NAME unit.robust COMMAND test_robust ${CMAKE_BINARY_DIR})
hem_test_exe(test_pic unit/test_pic.c)
add_test(NAME unit.pic COMMAND test_pic)
# the CPU solver on several threads: same fields as one thread; the particle checks again with
# the push and deposit split over threads
# the run activity (no App Nap or idle sleep while a run goes)
hem_test_exe(test_activity unit/test_activity.c)
add_test(NAME unit.activity COMMAND test_activity)
set_tests_properties(unit.activity PROPERTIES LABELS "unit" TIMEOUT 120)
hem_test_exe(test_cpu_threads unit/test_cpu_threads.c)
add_test(NAME unit.cpu_threads COMMAND test_cpu_threads)
add_test(NAME unit.pic_threads COMMAND test_pic)
set_tests_properties(unit.cpu_threads PROPERTIES LABELS "unit" TIMEOUT 600)
set_tests_properties(unit.pic_threads PROPERTIES LABELS "unit" TIMEOUT 900
                     ENVIRONMENT "HEM_THREADS=3")
# timings of the CPU solver (label "bench": not part of the unit runs)
hem_test_exe(bench_cpu bench/bench_cpu.c)
add_test(NAME bench.cpu COMMAND bench_cpu)
set_tests_properties(bench.cpu PROPERTIES LABELS "bench" TIMEOUT 1800)
# timings of the GPU reductions and the conjugate gradients, with and without subgroups
hem_test_exe(bench_numerics bench/bench_numerics.c)
add_test(NAME bench.numerics COMMAND bench_numerics)
add_test(NAME bench.numerics_workgroup COMMAND ${CMAKE_COMMAND} -E env HEM_GPU_SUBGROUPS=0
         $<TARGET_FILE:bench_numerics>)
set_tests_properties(bench.numerics bench.numerics_workgroup PROPERTIES LABELS "bench" TIMEOUT 1800)
# timings of the CAD kernel's exact predicates
hem_test_exe(bench_cad bench/bench_cad.c)
add_test(NAME bench.cad COMMAND bench_cad)
set_tests_properties(bench.cad PROPERTIES LABELS "bench" TIMEOUT 600)
# timings of the GPU solver (label "bench"; .github/workflows/bench.yml compares two refs)
hem_test_exe(bench_gpu bench/bench_gpu.c)
add_test(NAME bench.gpu COMMAND bench_gpu)
set_tests_properties(bench.gpu PROPERTIES LABELS "bench" TIMEOUT 1800)
# reference workloads (PLAN.md Phase 12e item 1, Phase 12f): steps/s and Mcell/s per scene
hem_test_exe(bench_workloads bench/bench_workloads.c)
target_compile_definitions(bench_workloads PRIVATE HEM_BENCH_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
                                                   HEM_BENCH_IN_TREE=1)
add_test(NAME bench.workloads COMMAND bench_workloads --repeat 1)
set_tests_properties(bench.workloads PROPERTIES LABELS "bench" TIMEOUT 1800)
# ... and a few steps of each on every GPU job, so the workloads keep loading and running
add_test(NAME gpu.bench_workloads COMMAND bench_workloads --repeat 1 --scale 0.05)
set_tests_properties(gpu.bench_workloads PROPERTIES LABELS "gpu" TIMEOUT 900)

# MSL against WGSL for the FDTD field updates on Apple GPUs (docs/metal-kernels.md)
if(APPLE)
  hem_test_exe(bench_metal bench/bench_metal.m)
  target_include_directories(bench_metal PRIVATE ${CMAKE_BINARY_DIR}/generated)
  target_compile_options(bench_metal PRIVATE -fobjc-arc)
  target_link_libraries(bench_metal PRIVATE "-framework Foundation" "-framework Metal")
  add_test(NAME bench.metal COMMAND bench_metal 48)
  set_tests_properties(bench.metal PROPERTIES LABELS "bench" TIMEOUT 1800)
endif()
hem_test_exe(test_mcp unit/test_mcp.c)
target_link_libraries(test_mcp PRIVATE hem_mcp)
add_test(NAME unit.mcp COMMAND test_mcp ${CMAKE_SOURCE_DIR}/examples ${CMAKE_BINARY_DIR}/mcp-out)
set_tests_properties(unit.mcp PROPERTIES LABELS "unit" TIMEOUT 1200)
hem_test_exe(test_mcp_world unit/test_mcp_world.c)
target_link_libraries(test_mcp_world PRIVATE hem_mcp)
add_test(NAME unit.mcp_world COMMAND test_mcp_world ${CMAKE_BINARY_DIR}/mcp-world-out)
set_tests_properties(unit.mcp_world PROPERTIES LABELS "unit" TIMEOUT 1200)
# MCP validation tools: the cases and standards listed, the thermodynamic cases run, a report
hem_test_exe(test_mcp_validation unit/test_mcp_validation.c)
target_link_libraries(test_mcp_validation PRIVATE hem_mcp)
add_test(NAME unit.mcp_validation COMMAND test_mcp_validation ${CMAKE_BINARY_DIR}/mcp-validation-out)
set_tests_properties(unit.mcp_validation PROPERTIES LABELS "unit" TIMEOUT 300)
# MCP acoustics tools: set-up, report, paged probes and spectra, maps, room acoustics, WAV
hem_test_exe(test_mcp_acoustics unit/test_mcp_acoustics.c)
target_link_libraries(test_mcp_acoustics PRIVATE hem_mcp)
add_test(NAME unit.mcp_acoustics COMMAND test_mcp_acoustics ${CMAKE_BINARY_DIR}/mcp-acoustics-out)
set_tests_properties(unit.mcp_acoustics PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_mcp_rigid unit/test_mcp_rigid.c)
target_link_libraries(test_mcp_rigid PRIVATE hem_mcp)
add_test(NAME unit.mcp_rigid COMMAND test_mcp_rigid ${CMAKE_BINARY_DIR}/mcp-rigid-out)
set_tests_properties(unit.mcp_rigid PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_coupling_advice unit/test_coupling_advice.c)
target_link_libraries(test_coupling_advice PRIVATE hem_mcp)
add_test(NAME unit.coupling_advice COMMAND test_coupling_advice ${CMAKE_BINARY_DIR}/coupling-advice-out)
set_tests_properties(unit.coupling_advice PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_mcp_lagrangian unit/test_mcp_lagrangian.c)
target_link_libraries(test_mcp_lagrangian PRIVATE hem_mcp)
add_test(NAME unit.mcp_lagrangian COMMAND test_mcp_lagrangian ${CMAKE_BINARY_DIR}/mcp-lagrangian-out)
set_tests_properties(unit.mcp_lagrangian PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_mcp_fluid unit/test_mcp_fluid.c)
target_link_libraries(test_mcp_fluid PRIVATE hem_mcp)
add_test(NAME unit.mcp_fluid COMMAND test_mcp_fluid ${CMAKE_BINARY_DIR}/mcp-fluid-out)
set_tests_properties(unit.mcp_fluid PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_mcp_struct unit/test_mcp_struct.c)
target_link_libraries(test_mcp_struct PRIVATE hem_mcp)
add_test(NAME unit.mcp_struct COMMAND test_mcp_struct ${CMAKE_BINARY_DIR}/mcp-struct-out)
set_tests_properties(unit.mcp_struct PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_mcp_limits unit/test_mcp_limits.c)
target_link_libraries(test_mcp_limits PRIVATE hem_mcp)
add_test(NAME unit.mcp_limits COMMAND test_mcp_limits ${CMAKE_BINARY_DIR}/mcp-limits-out)
set_tests_properties(unit.mcp_limits PROPERTIES LABELS "unit" TIMEOUT 600)
# MCP revision 2026-07-28 next to the handshake revisions; tool schemas are JSON Schema 2020-12
hem_test_exe(test_mcp_modern unit/test_mcp_modern.c)
target_link_libraries(test_mcp_modern PRIVATE hem_mcp)
add_test(NAME unit.mcp_modern COMMAND test_mcp_modern ${CMAKE_BINARY_DIR}/mcp-modern-out)
set_tests_properties(unit.mcp_modern PROPERTIES LABELS "unit" TIMEOUT 600)
# the app's UI tree over MCP with a stand-in app: app_ui_tree / app_ui_act only with the app,
# arguments passed on, the hem://ui/tree resource and its subscribers
hem_test_exe(test_mcp_ui unit/test_mcp_ui.c)
target_link_libraries(test_mcp_ui PRIVATE hem_mcp)
add_test(NAME unit.mcp_ui COMMAND test_mcp_ui ${CMAKE_BINARY_DIR}/mcp-ui-out)
set_tests_properties(unit.mcp_ui PROPERTIES LABELS "unit" TIMEOUT 300)
# custom features (PLAN.md C0.6): parameters validate like a built-in set, calls regenerate
# when an input changes, undo restores, the app's inspector edits calls, MCP runs and lists them
hem_test_exe(test_custom_feature unit/test_custom_feature.c ${CMAKE_SOURCE_DIR}/src/app/inspect.c)
target_link_libraries(test_custom_feature PRIVATE hem_mcp hem_cjson)
add_test(NAME unit.custom_feature COMMAND test_custom_feature ${CMAKE_BINARY_DIR}/custom-feature-out)
set_tests_properties(unit.custom_feature PROPERTIES LABELS "unit" TIMEOUT 300)
hem_test_exe(test_mcp_doc unit/test_mcp_doc.c)
target_link_libraries(test_mcp_doc PRIVATE hem_mcp)
add_test(NAME unit.mcp_doc COMMAND test_mcp_doc ${CMAKE_BINARY_DIR}/mcp-doc-out)
# the design sections: operators, undo, loader, versions, .hem and MCP sketch_get / design_get
hem_test_exe(test_cad_doc unit/test_cad_doc.c)
target_link_libraries(test_cad_doc PRIVATE hem_mcp hem_cjson)
add_test(NAME unit.cad_doc COMMAND test_cad_doc ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(unit.cad_doc PROPERTIES LABELS "unit" TIMEOUT 600)
# project capabilities in the document: what each example uses, off and on byte for byte,
# loader, writer and .hem round trips, undo, and operators refused while their capability is off
hem_test_exe(test_capabilities unit/test_capabilities.c)
target_link_libraries(test_capabilities PRIVATE hem_cjson)
add_test(NAME unit.capabilities COMMAND test_capabilities ${CMAKE_SOURCE_DIR}/examples
                                        ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME unit.capability_suggest COMMAND test_capabilities ${CMAKE_SOURCE_DIR}/examples
                                              ${CMAKE_CURRENT_BINARY_DIR} suggest)
set_tests_properties(unit.capabilities unit.capability_suggest PROPERTIES LABELS "unit"
                     TIMEOUT 120)
# layout presets: described, following the capabilities, never a view that is off
hem_test_exe(test_layout_presets unit/test_layout_presets.c ${CMAKE_SOURCE_DIR}/src/app/layouts.c)
target_link_libraries(test_layout_presets PRIVATE hem_cjson)
add_test(NAME unit.layout_presets COMMAND test_layout_presets)
set_tests_properties(unit.layout_presets PROPERTIES LABELS "unit" TIMEOUT 120)
# the tools registry: the Tools tab's lists for every selection kind, and the one keymap
hem_test_exe(test_tools unit/test_tools.c)
target_link_libraries(test_tools PRIVATE hem_cjson)
add_test(NAME unit.tools_context COMMAND test_tools context)
add_test(NAME unit.keymap_clash COMMAND test_tools keymap)
set_tests_properties(unit.tools_context unit.keymap_clash PROPERTIES LABELS "unit" TIMEOUT 120)
hem_test_exe(test_operator_parity unit/test_operator_parity.c)
target_link_libraries(test_operator_parity PRIVATE hem_mcp hem_cjson)
add_test(NAME unit.operator_parity COMMAND test_operator_parity ${CMAKE_BINARY_DIR}/op-parity-out)
set_tests_properties(unit.mcp_doc unit.operator_parity PROPERTIES LABELS "unit" TIMEOUT 600)
hem_test_exe(test_option_parity unit/test_option_parity.c ${CMAKE_SOURCE_DIR}/src/app/inspect.c)
target_link_libraries(test_option_parity PRIVATE hem_mcp)
add_test(NAME unit.option_parity COMMAND test_option_parity ${CMAKE_BINARY_DIR}/option-parity-out)
set_tests_properties(unit.option_parity PROPERTIES LABELS "unit" TIMEOUT 900)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME unit.mcp_smoke
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/mcp/smoke.py
                   $<TARGET_FILE:hem-mcp> ${CMAKE_BINARY_DIR}/mcp-smoke)
  set_tests_properties(unit.mcp_smoke PROPERTIES LABELS "unit" TIMEOUT 600)
endif()
if(Python3_FOUND)
  # every colour, radius, size and type size the app draws is a token by role (ISO 9241-112,
  # 9241-125; PLAN.md Phase 12c item 3)
  add_test(NAME unit.ui_tokens
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/lint/ui_tokens.py
                   ${CMAKE_SOURCE_DIR})
  set_tests_properties(unit.ui_tokens PROPERTIES LABELS "unit" TIMEOUT 60)
  # ... and the check itself fails on the literals it is meant to catch
  add_test(NAME unit.ui_tokens_self_test
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/lint/ui_tokens.py --self-test)
  set_tests_properties(unit.ui_tokens_self_test PROPERTIES LABELS "unit" TIMEOUT 60)

  # no rim, border or stroke on glass, switches or controls (DESIGN.md, "No rims, no borders")
  add_test(NAME unit.no_rims
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/lint/no_rims.py
                   ${CMAKE_SOURCE_DIR})
  set_tests_properties(unit.no_rims PROPERTIES LABELS "unit" TIMEOUT 60)
  # no corner radius above 8 px at 1x (DESIGN.md, "Corner radii")
  add_test(NAME unit.radius_cap
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/lint/radius_cap.py
                   ${CMAKE_SOURCE_DIR})
  set_tests_properties(unit.radius_cap PROPERTIES LABELS "unit" TIMEOUT 60)

  # the design-token map's checks are its tokens' (tools/design_tokens.py)
  add_test(NAME unit.design_tokens
           COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/design_tokens.py check
                   ${CMAKE_SOURCE_DIR}/docs/design/harc-tokens.json)
  set_tests_properties(unit.design_tokens PROPERTIES LABELS "unit" TIMEOUT 60)

  # numbers on screen go through the SI helpers (ISO 80000-1, SI Brochure)
  add_test(NAME unit.units_on_screen
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/lint/units_on_screen.py
                   ${CMAKE_SOURCE_DIR})
  set_tests_properties(unit.units_on_screen PROPERTIES LABELS "unit" TIMEOUT 60)
  add_test(NAME unit.cli_particles
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/cli/particles_csv.py
                   $<TARGET_FILE:hem-cli> ${CMAKE_CURRENT_SOURCE_DIR}/data/particle_beam.json
                   ${CMAKE_BINARY_DIR}/cli-particles)
  set_tests_properties(unit.cli_particles PROPERTIES LABELS "unit" TIMEOUT 600)
endif()
hem_test_exe(test_history unit/test_history.c ${CMAKE_SOURCE_DIR}/src/app/history.c)
target_link_libraries(test_history PRIVATE hem_cjson)
add_test(NAME unit.history COMMAND test_history ${CMAKE_SOURCE_DIR}/examples)
# the app's log buffer: lines from several threads while the UI reads and clears
hem_test_exe(test_logbuf unit/test_logbuf.c ${CMAKE_SOURCE_DIR}/src/app/logbuf.c)
add_test(NAME unit.logbuf COMMAND test_logbuf)
set_tests_properties(unit.logbuf PROPERTIES LABELS "unit" TIMEOUT 300)
# frames drawn while a window is resized: never nested, only in the loop's wait, not at 0 x 0
hem_test_exe(test_live_resize unit/test_live_resize.c ${CMAKE_SOURCE_DIR}/src/app/live_resize.c)
add_test(NAME unit.live_resize COMMAND test_live_resize)
set_tests_properties(unit.live_resize PROPERTIES LABELS "unit" TIMEOUT 60)
# files the system asks to open (a file manager's launch, the open queue): docs/hem-format.md
hem_test_exe(test_open_docs unit/test_open_docs.c ${CMAKE_SOURCE_DIR}/src/platform/open_docs.c)
add_test(NAME unit.open_docs COMMAND test_open_docs)
set_tests_properties(unit.open_docs PROPERTIES LABELS "unit" TIMEOUT 60)
# the command line as UTF-8 (UTF-16 from Windows, the path a second launch forwards); on
# Windows also the split of a command line with non-ASCII paths (CommandLineToArgvW)
hem_test_exe(test_cmdline_utf8 unit/test_cmdline_utf8.c ${CMAKE_SOURCE_DIR}/src/platform/cmdline_utf8.c)
if(WIN32)
  target_link_libraries(test_cmdline_utf8 PRIVATE shell32)
endif()
add_test(NAME unit.cmdline_utf8 COMMAND test_cmdline_utf8)
set_tests_properties(unit.cmdline_utf8 PROPERTIES LABELS "unit" TIMEOUT 60)
# the timeline's loop and markers: points, markers and playback over recorded frames
hem_test_exe(test_timeline_marks unit/test_timeline_marks.c ${CMAKE_SOURCE_DIR}/src/app/timeline_marks.c)
add_test(NAME unit.timeline_marks COMMAND test_timeline_marks)
set_tests_properties(unit.timeline_marks PROPERTIES LABELS "unit" TIMEOUT 60)
# auto speed: the steps per frame reach what fits the solver-time target from any start
hem_test_exe(test_sim_speed unit/test_sim_speed.c ${CMAKE_SOURCE_DIR}/src/app/sim_speed.c)
add_test(NAME unit.sim_speed COMMAND test_sim_speed)
set_tests_properties(unit.sim_speed PROPERTIES LABELS "unit" TIMEOUT 60)
if(TARGET hem_nuklear)
  # the UI's draw data without a GPU: 32-bit indices past 65 535 vertices, and a frame over
  # the buffer cap drawn by whole commands
  # the glass blur drawn only where each container needs it gives the same backdrop
  hem_test_exe(test_glass_region unit/test_glass_region.c ${CMAKE_SOURCE_DIR}/src/app/glass_region.c)
  add_test(NAME unit.glass_region COMMAND test_glass_region)
  set_tests_properties(unit.glass_region PROPERTIES LABELS "unit" TIMEOUT 120)
  hem_test_exe(test_ui_drawdata unit/test_ui_drawdata.c ${CMAKE_SOURCE_DIR}/src/app/ui_drawdata.c)
  target_link_libraries(test_ui_drawdata PRIVATE hem_nuklear)
  add_test(NAME unit.ui_drawdata COMMAND test_ui_drawdata)
  set_tests_properties(unit.ui_drawdata PROPERTIES LABELS "unit" TIMEOUT 120)
endif()
if(APPLE)
  # the system menu bar built from a menu model, without an event loop
  hem_test_exe(test_menubar unit/test_menubar.c ${CMAKE_SOURCE_DIR}/src/platform/menubar_macos.c)
  target_link_libraries(test_menubar PRIVATE "-framework Cocoa" objc)
  add_test(NAME unit.menubar COMMAND test_menubar)
  set_tests_properties(unit.menubar PROPERTIES LABELS "unit" TIMEOUT 120)
endif()
set_tests_properties(unit.core unit.scene unit.checks unit.slice_image unit.robust unit.pic
                     unit.history unit.photons unit.si_units unit.volume_map unit.scale unit.review unit.cad_snap
                     unit.scroll_input unit.click_queue unit.numerics unit.world unit.checkpoint unit.hemfile
                     unit.project
                     unit.scene_v2 unit.frames unit.world_options unit.doc unit.entity unit.cad_predicates unit.cad_curves unit.cad_solver unit.cad_sdf_program unit.cad_edit unit.cad_snap unit.doc_ids unit.graph unit.cad_expr
                     unit.dft_decim unit.fft unit.nf2ff unit.options unit.decomp unit.contrast unit.welcome_bg
                     unit.ui_scale unit.cam3d unit.plot_cols unit.brand_fit unit.graph
                     unit.a11y unit.a11y_tree unit.cad_sdf
                     unit.a11y_json unit.doc_ids
                     unit.colormap_cvd
                     unit.parse_num unit.cad_expr
                     PROPERTIES LABELS "unit")

# hem-cli world: a heat scene with options edited from the command line, probes, a checkpoint
# and a resumed run; a bad option is refused
set(HEM_CLI_WORLD_ARGS ${CMAKE_SOURCE_DIR}/examples/world/heat_mars_plate.json
    --heat-scheme crank_nicolson --heat-device cpu --set physics/heat/boundaries/0/h=1.2
    --ambient 200 --probe heat.T@0.1,0.1,0.0015 --probe heat.T@0.005,0.005,0.0005)
add_test(NAME unit.cli_world COMMAND hem-cli world ${HEM_CLI_WORLD_ARGS} --until 600
         -o ${CMAKE_BINARY_DIR}/cli_world.csv --save-checkpoint ${CMAKE_BINARY_DIR}/cli_world.ckpt)
add_test(NAME unit.cli_world_resume COMMAND hem-cli world ${HEM_CLI_WORLD_ARGS} --until 1200
         --load-checkpoint ${CMAKE_BINARY_DIR}/cli_world.ckpt -o ${CMAKE_BINARY_DIR}/cli_world2.csv)
add_test(NAME unit.cli_world_refused COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/heat_mars_plate.json --heat-scheme sideways)
set_tests_properties(unit.cli_world PROPERTIES LABELS "unit" TIMEOUT 300
                     FIXTURES_SETUP cli_world_ckpt)
set_tests_properties(unit.cli_world_resume PROPERTIES LABELS "unit" TIMEOUT 300
                     FIXTURES_REQUIRED cli_world_ckpt)
set_tests_properties(unit.cli_world_refused PROPERTIES LABELS "unit" WILL_FAIL TRUE)
# hem-cli world with acoustics: options from the command line, probe series, room acoustics
# and a WAV file; a refused option
add_test(NAME unit.cli_acoustics COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/acoustics_heated_duct.json --until 0.05
         --ac-device cpu --acoustics courant=0.8 --ac-probes ${CMAKE_BINARY_DIR}/cli_ac.csv
         --ac-room mic --ac-wav mic=${CMAKE_BINARY_DIR}/cli_ac.wav --ac-rate 44100)
add_test(NAME unit.cli_acoustics_refused COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/acoustics_heated_duct.json --acoustics courant=2)
set_tests_properties(unit.cli_acoustics PROPERTIES LABELS "unit" TIMEOUT 300)
set_tests_properties(unit.cli_acoustics_refused PROPERTIES LABELS "unit" WILL_FAIL TRUE)
# hem-cli world with rigid bodies: options from the command line, a field probe and a
# checkpoint; a refused option
add_test(NAME unit.cli_rigid COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/rigid_playground.json --until 0.5
         --set physics/bodies/bodies/3/restitution=0.9 --probe bodies.body_id@1.2,0.6,1.2
         -o ${CMAKE_BINARY_DIR}/cli_rigid.csv --save-checkpoint ${CMAKE_BINARY_DIR}/cli_rigid.ckpt)
add_test(NAME unit.cli_rigid_refused COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/rigid_playground.json
         --set physics/bodies/time_step=0)
set_tests_properties(unit.cli_rigid PROPERTIES LABELS "unit" TIMEOUT 300)
set_tests_properties(unit.cli_rigid_refused PROPERTIES LABELS "unit" WILL_FAIL TRUE)
# hem-cli world with particles: an option and the device from the command line, the particle CSV
# and a checkpoint; an unknown option refused
add_test(NAME unit.cli_lagrangian COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_hopper.json --until 0.2
         --lagrangian seed=7 --lg-device cpu --lg-csv ${CMAKE_BINARY_DIR}/cli_lagrangian.csv
         --save-checkpoint ${CMAKE_BINARY_DIR}/cli_lagrangian.ckpt)
add_test(NAME unit.cli_lagrangian_refused COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_hopper.json --lagrangian colour=7)
# the sand column example (material point method) for a short while, with its report
add_test(NAME unit.cli_sand_column COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_sand_column.json --until 0.1
         --lg-device cpu --lg-csv ${CMAKE_BINARY_DIR}/cli_sand_column.csv)
set_tests_properties(unit.cli_sand_column PROPERTIES LABELS "unit" TIMEOUT 300)
set_tests_properties(unit.cli_lagrangian PROPERTIES LABELS "unit" TIMEOUT 300)
set_tests_properties(unit.cli_lagrangian_refused PROPERTIES LABELS "unit" WILL_FAIL TRUE)
# the SPH dam-break example on the CPU, with a module option from the command line
add_test(NAME unit.cli_lagrangian_sph COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_dam_break.json --until 0.05
         --lagrangian sph_viscosity=0.03 --lg-device cpu
         --lg-csv ${CMAKE_BINARY_DIR}/cli_lagrangian_sph.csv)
set_tests_properties(unit.cli_lagrangian_sph PROPERTIES LABELS "unit" TIMEOUT 300
                     PASS_REGULAR_EXPRESSION "SPH: h 0.0045 m")
# hem-cli world with droplets in a flow, two-way coupled: the drag force and impulse in the report
add_test(NAME unit.cli_droplets COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_spray.json --until 0.2
         --lagrangian carrier_viscosity=1.0016e-3 --lg-device cpu)
set_tests_properties(unit.cli_droplets PROPERTIES LABELS "unit" TIMEOUT 300
                     PASS_REGULAR_EXPRESSION "drag on the carrier")
# hem-cli world with grains: sand poured into a pile and sand settling through water (two-way):
# the grains' sub-steps, contacts and energy budget in the report; the particle CSV
add_test(NAME unit.cli_dem COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_sand_pile.json --until 0.2 --lg-device cpu
         --lg-csv ${CMAKE_BINARY_DIR}/cli_dem.csv)
add_test(NAME unit.cli_dem_settling COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_sand_settling.json --until 0.03
         --lg-device cpu --fluid device=cpu)
set_tests_properties(unit.cli_dem unit.cli_dem_settling PROPERTIES LABELS "unit" TIMEOUT 600
                     PASS_REGULAR_EXPRESSION "grains' energy")
# the air spray (a dense mist, two-way coupled) on the lattice Boltzmann and projection solvers
add_test(NAME unit.cli_spray_air_lbm COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_spray_air.json --until 0.05 --lg-device cpu
         --fluid device=cpu)
add_test(NAME unit.cli_spray_air_projection COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/particles_spray_air.json --until 0.05 --lg-device cpu
         --fluid device=cpu --fluid solver=projection)
set_tests_properties(unit.cli_spray_air_lbm unit.cli_spray_air_projection PROPERTIES LABELS
                     "unit" TIMEOUT 300 PASS_REGULAR_EXPRESSION "drag on the carrier"
                     FAIL_REGULAR_EXPRESSION "FAIL|unstable")
# hem-cli world with flow: options from the command line, the probe and force series, the
# report; a refused option
add_test(NAME unit.cli_fluid COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/fluid_cylinder.json --until 2 --window 1
         --fl-device cpu --fluid collision=trt --fl-series ${CMAKE_BINARY_DIR}/cli_fl.csv)
add_test(NAME unit.cli_fluid_refused COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/fluid_cylinder.json --fluid mach=2)
# two fluid modules side by side, each with its own solver (lattice Boltzmann and projection)
add_test(NAME unit.cli_fluid_two_solvers COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/fluid_convection_two_solvers.json --until 0.5
         --window 0.25)
set_tests_properties(unit.cli_fluid_two_solvers PROPERTIES LABELS "unit" TIMEOUT 300)
# the compressible examples: a shock tube and a blast in a street
add_test(NAME unit.cli_fluid_shock_tube COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/fluid_shock_tube.json)
add_test(NAME unit.cli_fluid_blast COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/fluid_blast.json --until 0.001 --window 0.0005)
set_tests_properties(unit.cli_fluid_shock_tube unit.cli_fluid_blast PROPERTIES LABELS "unit"
                                                                    TIMEOUT 300)
set_tests_properties(unit.cli_fluid PROPERTIES LABELS "unit" TIMEOUT 300)
set_tests_properties(unit.cli_fluid_refused PROPERTIES LABELS "unit" WILL_FAIL TRUE)
# hem-cli world with structures: options from the command line, the probe series, the report
# (waves, and statics of the bracket example); a refused option
add_test(NAME unit.cli_struct COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/struct_seismic.json --until 0.02 --window 0.01
         --st-device cpu --struct mechanisms=2 --st-probes ${CMAKE_BINARY_DIR}/cli_st.csv)
add_test(NAME unit.cli_struct_static COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/struct_bracket_cli.json --st-device cpu
         --struct tolerance=1e-9)
add_test(NAME unit.cli_struct_refused COMMAND hem-cli world
         ${CMAKE_SOURCE_DIR}/examples/world/struct_seismic.json --struct courant=2)
set_tests_properties(unit.cli_struct unit.cli_struct_static PROPERTIES LABELS "unit" TIMEOUT 300)
set_tests_properties(unit.cli_struct_refused PROPERTIES LABELS "unit" WILL_FAIL TRUE)

# public API: compiled against include/ only
add_executable(test_api api/test_api.c)
target_link_libraries(test_api PRIVATE hem_core)
if(UNIX)
  target_link_libraries(test_api PRIVATE m)
endif()
hem_set_warnings(test_api)
add_test(NAME unit.api COMMAND test_api ${CMAKE_SOURCE_DIR}/examples ${CMAKE_BINARY_DIR})
set_tests_properties(unit.api PROPERTIES LABELS "unit" TIMEOUT 600)
add_executable(test_abi api/test_abi.c)
target_link_libraries(test_abi PRIVATE hem_core)
hem_set_warnings(test_abi)
add_test(NAME unit.abi COMMAND test_abi ${CMAKE_CURRENT_SOURCE_DIR}/api)
set_tests_properties(unit.abi PROPERTIES LABELS "unit")
add_test(NAME gpu.api COMMAND test_api ${CMAKE_SOURCE_DIR}/examples ${CMAKE_BINARY_DIR} --gpu)
set_tests_properties(gpu.api PROPERTIES LABELS "gpu" TIMEOUT 900)

# ---------------------------------------------------------------- validation
# electron swarm in argon with Monte Carlo collisions (6.2): the full set of fields nightly
hem_test_exe(val_argon_swarm validation/val_argon_swarm.c)
target_link_libraries(val_argon_swarm PRIVATE hem_validation hem_cjson)
add_test(NAME validation.argon_swarm.cpu COMMAND val_argon_swarm)
set_tests_properties(validation.argon_swarm.cpu PROPERTIES LABELS "nightly;validation"
                     TIMEOUT 14400)
hem_test_exe(val_paschen validation/val_paschen.c)
target_link_libraries(val_paschen PRIVATE hem_validation hem_cjson)
add_test(NAME validation.paschen.cpu COMMAND val_paschen)
set_tests_properties(validation.paschen.cpu PROPERTIES LABELS "nightly;validation" TIMEOUT 7200)

hem_test_exe(val_cavity validation/val_cavity.c)
add_test(NAME validation.cavity.cpu COMMAND val_cavity --cpu)
set_tests_properties(validation.cavity.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.cavity.gpu COMMAND val_cavity --gpu)
set_tests_properties(validation.cavity.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_conformal validation/val_conformal.c)
add_test(NAME validation.conformal.cpu COMMAND val_conformal)
set_tests_properties(validation.conformal.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.conformal.gpu COMMAND val_conformal --gpu)
set_tests_properties(validation.conformal.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_thinwire validation/val_thinwire.c)
add_test(NAME validation.thinwire.cpu COMMAND val_thinwire)
set_tests_properties(validation.thinwire.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.thinwire.gpu COMMAND val_thinwire --gpu)
set_tests_properties(validation.thinwire.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_sheet validation/val_sheet.c)
add_test(NAME validation.sheet.cpu COMMAND val_sheet)
set_tests_properties(validation.sheet.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.sheet.gpu COMMAND val_sheet --gpu)
set_tests_properties(validation.sheet.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_cpml validation/val_cpml.c)
add_test(NAME validation.cpml.cpu COMMAND val_cpml)
set_tests_properties(validation.cpml.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 1200)

hem_test_exe(val_fresnel validation/val_fresnel.c)
add_test(NAME validation.fresnel.cpu COMMAND val_fresnel)
set_tests_properties(validation.fresnel.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.fresnel.gpu COMMAND val_fresnel --gpu)
set_tests_properties(validation.fresnel.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_absorber validation/val_absorber.c)
add_test(NAME validation.absorber.cpu COMMAND val_absorber)
set_tests_properties(validation.absorber.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.absorber.gpu COMMAND val_absorber --gpu)
set_tests_properties(validation.absorber.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_dispersive validation/val_dispersive.c)
add_test(NAME validation.dispersive.cpu COMMAND val_dispersive)
set_tests_properties(validation.dispersive.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.dispersive.gpu COMMAND val_dispersive --gpu)
set_tests_properties(validation.dispersive.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_rcs validation/val_rcs.c)
add_test(NAME validation.rcs.cpu COMMAND val_rcs)
set_tests_properties(validation.rcs.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 1200)
add_test(NAME validation.rcs.gpu COMMAND val_rcs --gpu)
set_tests_properties(validation.rcs.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 1200)

hem_test_exe(val_dft_decim validation/val_dft_decim.c)
add_test(NAME validation.dft_decim.cpu COMMAND val_dft_decim)
set_tests_properties(validation.dft_decim.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 1200)
add_test(NAME validation.dft_decim.gpu COMMAND val_dft_decim --gpu)
set_tests_properties(validation.dft_decim.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 1200)

hem_test_exe(val_ports validation/val_ports.c)
add_test(NAME validation.ports.cpu COMMAND val_ports)
set_tests_properties(validation.ports.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.ports.gpu COMMAND val_ports --gpu)
set_tests_properties(validation.ports.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

hem_test_exe(val_dipole validation/val_dipole.c)
add_test(NAME validation.dipole.cpu COMMAND val_dipole)
set_tests_properties(validation.dipole.cpu PROPERTIES LABELS "unit;validation" TIMEOUT 900)
add_test(NAME validation.dipole.gpu COMMAND val_dipole --gpu)
set_tests_properties(validation.dipole.gpu PROPERTIES LABELS "gpu;validation" TIMEOUT 900)

# ---------------------------------------------------------------- GPU (needs an adapter)
hem_test_exe(test_gpu_vs_cpu gpu/test_gpu_vs_cpu.c)
# particles through the public API: the same checks on the CPU reference and the GPU
hem_test_exe(test_pic_backends gpu/test_pic_backends.c)
add_test(NAME unit.pic_backends COMMAND test_pic_backends --cpu)
set_tests_properties(unit.pic_backends PROPERTIES LABELS "unit" TIMEOUT 1800)
add_test(NAME gpu.pic COMMAND test_pic_backends --gpu)
set_tests_properties(gpu.pic PROPERTIES LABELS "gpu" TIMEOUT 1800)
# workgroup shape tuning: the per-adapter cache (unit) and the tuner on a small box (gpu)
hem_test_exe(test_gpu_tune gpu/test_gpu_tune.c)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/tune-cache ${CMAKE_BINARY_DIR}/tune-gpu)
add_test(NAME unit.gpu_tune_cache COMMAND test_gpu_tune --cache ${CMAKE_BINARY_DIR}/tune-cache)
set_tests_properties(unit.gpu_tune_cache PROPERTIES LABELS "unit" TIMEOUT 60)
add_test(NAME gpu.tune COMMAND test_gpu_tune --gpu ${CMAKE_BINARY_DIR}/tune-gpu)
set_tests_properties(gpu.tune PROPERTIES LABELS "gpu" TIMEOUT 900)
# kinetic and field energy summed on the GPU against host sums and the CPU reference; the
# _workgroup runs take the workgroup-memory path on a GPU that has subgroups
hem_test_exe(test_reduce gpu/test_reduce.c)
add_test(NAME gpu.reduce COMMAND test_reduce)
add_test(NAME gpu.reduce_workgroup COMMAND ${CMAKE_COMMAND} -E env HEM_GPU_SUBGROUPS=0
         $<TARGET_FILE:test_reduce>)
set_tests_properties(gpu.reduce gpu.reduce_workgroup PROPERTIES LABELS "gpu" TIMEOUT 900)
# the subgroup variant of the reduction shaders
hem_test_exe(test_reduce_variant unit/test_reduce_variant.c)
add_test(NAME unit.reduce_variant COMMAND test_reduce_variant)
set_tests_properties(unit.reduce_variant PROPERTIES LABELS "unit" TIMEOUT 60)
# the FDTD preview precision (16-bit field storage): conversions (unit), accuracy against full
# precision, slices and saved runs (gpu)
hem_test_exe(test_gpu_f16 gpu/test_gpu_f16.c)
add_test(NAME unit.half_convert COMMAND test_gpu_f16 --convert)
set_tests_properties(unit.half_convert PROPERTIES LABELS "unit" TIMEOUT 60)
add_test(NAME gpu.f16_preview COMMAND test_gpu_f16 --gpu)
set_tests_properties(gpu.f16_preview PROPERTIES LABELS "gpu" TIMEOUT 900)
# packed material indices on the GPU: layouts and round trips (unit), every layout against the
# unpacked one bit for bit (gpu)
hem_test_exe(test_gpu_mat_pack gpu/test_gpu_mat_pack.c)
add_test(NAME unit.mat_pack COMMAND test_gpu_mat_pack --unit)
set_tests_properties(unit.mat_pack PROPERTIES LABELS "unit" TIMEOUT 60)
add_test(NAME gpu.mat_pack COMMAND test_gpu_mat_pack --gpu ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(gpu.mat_pack PROPERTIES LABELS "gpu" TIMEOUT 900)
# shared numerics: reductions, scans, random numbers and Poisson solvers against the CPU
hem_test_exe(test_gpu_numerics gpu/test_gpu_numerics.c)
add_test(NAME gpu.numerics COMMAND test_gpu_numerics)
set_tests_properties(gpu.numerics PROPERTIES LABELS "gpu" TIMEOUT 900)
# readbacks in place on unified memory against readbacks through a staging copy: same bits
hem_test_exe(test_gpu_readback gpu/test_gpu_readback.c)
add_test(NAME gpu.readback COMMAND test_gpu_readback)
set_tests_properties(gpu.readback PROPERTIES LABELS "gpu" TIMEOUT 900)

add_test(NAME gpu.numerics_workgroup COMMAND ${CMAKE_COMMAND} -E env HEM_GPU_SUBGROUPS=0
         $<TARGET_FILE:test_gpu_numerics>)
set_tests_properties(gpu.numerics gpu.numerics_workgroup PROPERTIES LABELS "gpu" TIMEOUT 900)
# heat conduction on the GPU against the CPU reference
# signed distance fields in a sparse band on the GPU against the CPU reference
hem_test_exe(test_gpu_sdf gpu/test_gpu_sdf.c)
add_test(NAME gpu.cad_sdf COMMAND test_gpu_sdf)
set_tests_properties(gpu.cad_sdf PROPERTIES LABELS "gpu" TIMEOUT 900)

hem_test_exe(test_gpu_heat gpu/test_gpu_heat.c)
target_link_libraries(test_gpu_heat PRIVATE hem_cjson)
# every pull request: one case of each kind; nightly (.github/workflows/nightly.yml): all of them
add_test(NAME gpu.heat COMMAND test_gpu_heat --fast)
set_tests_properties(gpu.heat PROPERTIES LABELS "gpu;validation" TIMEOUT 1200)
add_test(NAME gpu.heat_full COMMAND test_gpu_heat)
set_tests_properties(gpu.heat_full PROPERTIES LABELS "nightly;validation" TIMEOUT 3600)
# linear acoustics on the GPU against the CPU reference and the analytic cases
hem_test_exe(test_gpu_acoustics gpu/test_gpu_acoustics.c)
target_link_libraries(test_gpu_acoustics PRIVATE hem_cjson)
add_test(NAME gpu.acoustics COMMAND test_gpu_acoustics)
set_tests_properties(gpu.acoustics PROPERTIES LABELS "gpu;validation" TIMEOUT 1200)
# elastodynamics on the GPU against the CPU reference; Lamb's problem; checkpoints bit for bit
hem_test_exe(test_gpu_struct gpu/test_gpu_struct.c)
target_link_libraries(test_gpu_struct PRIVATE hem_cjson)
add_test(NAME gpu.struct COMMAND test_gpu_struct)
set_tests_properties(gpu.struct PROPERTIES LABELS "gpu;validation" TIMEOUT 1800)
# particles on the GPU against the CPU reference: the radix sort and cell ranges bit for bit,
# Philox words bit for bit, a busy box (same counts, positions to single precision), the
# projectile, and checkpoints bit for bit on the GPU
hem_test_exe(test_gpu_lagrangian gpu/test_gpu_lagrangian.c)
target_link_libraries(test_gpu_lagrangian PRIVATE hem_cjson)
add_test(NAME gpu.lagrangian COMMAND test_gpu_lagrangian)
set_tests_properties(gpu.lagrangian PROPERTIES LABELS "gpu;validation" TIMEOUT 1800)
# fluid flow on the GPU against the CPU reference; Poiseuille in f32 and f16 storage; flow past
# a cylinder (Strouhal number and drag); checkpoints bit for bit
hem_test_exe(test_gpu_fluid gpu/test_gpu_fluid.c)
target_link_libraries(test_gpu_fluid PRIVATE hem_cjson)
add_test(NAME gpu.fluid COMMAND test_gpu_fluid ${CMAKE_SOURCE_DIR}/examples)
# two CPU threads: the cylinder example runs on the CPU to its end, and a runner whose every
# core it takes loses touch with GitHub (macos-x64 did, twice)
set_tests_properties(gpu.fluid PROPERTIES LABELS "gpu;validation" TIMEOUT 1800
                                          ENVIRONMENT "HEM_THREADS=2")
# the projection solver on the GPU against the CPU reference; the cavity (Ghia) and natural
# convection at Ra 1e5 (de Vahl Davis) on the GPU; checkpoints bit for bit
hem_test_exe(test_gpu_fluid_proj gpu/test_gpu_fluid_proj.c)
target_link_libraries(test_gpu_fluid_proj PRIVATE hem_cjson)
# every pull request: the GPU against the CPU and checkpoints; nightly: also the cavity and the
# convection (thousands of steps on the software adapters)
add_test(NAME gpu.fluid_proj COMMAND test_gpu_fluid_proj --fast)
set_tests_properties(gpu.fluid_proj PROPERTIES LABELS "gpu;validation" TIMEOUT 1800)
add_test(NAME gpu.fluid_proj_full COMMAND test_gpu_fluid_proj)
set_tests_properties(gpu.fluid_proj_full PROPERTIES LABELS "nightly;validation" TIMEOUT 3600)
# the compressible solver on the GPU against the CPU reference; Sod on the GPU; conservation;
# checkpoints bit for bit
hem_test_exe(test_gpu_fluid_comp gpu/test_gpu_fluid_comp.c)
target_link_libraries(test_gpu_fluid_comp PRIVATE hem_cjson)
add_test(NAME gpu.fluid_comp COMMAND test_gpu_fluid_comp)
set_tests_properties(gpu.fluid_comp PROPERTIES LABELS "gpu;validation" TIMEOUT 1800)
# the device gets the adapter's own buffer and workgroup limits
hem_test_exe(test_gpu_limits gpu/test_gpu_limits.c)
add_test(NAME gpu.limits COMMAND test_gpu_limits)
set_tests_properties(gpu.limits PROPERTIES LABELS "gpu" TIMEOUT 300)
add_test(NAME gpu.selftest COMMAND hem-cli --gpu-selftest)
add_test(NAME gpu.info COMMAND hem-cli --gpu-info)
add_test(NAME gpu.vs_cpu COMMAND test_gpu_vs_cpu)
hem_test_exe(test_multi_gpu gpu/test_multi_gpu.c)
add_test(NAME gpu.multi COMMAND test_multi_gpu ${CMAKE_SOURCE_DIR}/examples)
set_tests_properties(gpu.multi PROPERTIES LABELS "gpu" TIMEOUT 1800)
add_test(NAME gpu.cli_multi
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/dipole_freespace.json --steps 60
                 --gpus same:2 --halo 3 -o ${CMAKE_BINARY_DIR}/dipole_multi_probes.csv)
set_tests_properties(gpu.cli_multi PROPERTIES LABELS "gpu" TIMEOUT 600)
add_test(NAME gpu.cli_run
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/pec_cavity.json --steps 400
                 -o ${CMAKE_BINARY_DIR}/pec_cavity_probes.csv)
add_test(NAME gpu.cli_run_sphere
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json --steps 300
                 -o ${CMAKE_BINARY_DIR}/sphere_probes.csv)
add_test(NAME gpu.cli_run_plane_wave
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/plane_wave_sphere.json --steps 300
                 -o ${CMAKE_BINARY_DIR}/pw_probes.csv --out-dir ${CMAKE_BINARY_DIR}
                 --fields-vti ${CMAKE_BINARY_DIR}/pw_fields.vti)
add_test(NAME unit.cli_sparams_cpu
         COMMAND hem-cli sparams ${CMAKE_SOURCE_DIR}/examples/parallel_plate_ports.json --cpu
                 --out-dir ${CMAKE_BINARY_DIR})
set_tests_properties(unit.cli_sparams_cpu PROPERTIES LABELS "unit")
add_test(NAME unit.cli_run_fresnel_cpu
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/fresnel_halfspace.json --cpu --steps 400
                 -o ${CMAKE_BINARY_DIR}/fresnel_probes.csv --out-dir ${CMAKE_BINARY_DIR})
set_tests_properties(unit.cli_run_fresnel_cpu PROPERTIES LABELS "unit")
add_test(NAME gpu.cli_run_double_slit
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/double_slit.json
                 -o ${CMAKE_BINARY_DIR}/double_slit_probes.csv --out-dir ${CMAKE_BINARY_DIR})
add_test(NAME gpu.cli_run_dipole
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/dipole_freespace.json --steps 200
                 -o ${CMAKE_BINARY_DIR}/dipole_probes.csv)
set_tests_properties(gpu.selftest gpu.info gpu.vs_cpu gpu.cli_run gpu.cli_run_sphere
                     gpu.cli_run_dipole gpu.cli_run_plane_wave gpu.cli_run_double_slit
                     PROPERTIES LABELS "gpu")
add_test(NAME unit.cli_run_cpu
         COMMAND hem-cli run ${CMAKE_SOURCE_DIR}/examples/pec_cavity.json --cpu --steps 200
                 -o ${CMAKE_BINARY_DIR}/pec_cavity_cpu.csv)
set_tests_properties(unit.cli_run_cpu PROPERTIES LABELS "unit")
# hem-cli projects: a scene saved as a project, inspected and checked, its scene exported,
# and run from the project (docs/hem-format.md)
add_test(NAME unit.cli_project
         COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:hem-cli>
                 -DSCENE=${CMAKE_SOURCE_DIR}/examples/pec_cavity.json
                 -DOUT=${CMAKE_BINARY_DIR}/cli_project
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_project.cmake)
set_tests_properties(unit.cli_project PROPERTIES LABELS "unit" TIMEOUT 300)
add_test(NAME unit.cli_mesh_gate
         COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:hem-cli>
                 -DMESH=${CMAKE_SOURCE_DIR}/examples/meshes/corner_reflector.stl
                 -DOUT=${CMAKE_BINARY_DIR}/cli_mesh_gate
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_mesh_gate.cmake)
set_tests_properties(unit.cli_mesh_gate PROPERTIES LABELS "unit" TIMEOUT 300)

# ---------------------------------------------------------------- GUI smoke (needs a display)
if(HEM_BUILD_APP)
  add_test(NAME gui.smoke
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1600x900 --glass-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke.png)
  set_tests_properties(gui.smoke PROPERTIES LABELS "gui" TIMEOUT 600)
  add_test(NAME gui.smoke_3d
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/stl_corner_reflector.json --view 3d
                   --smoke-test 60 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d.png)
  add_test(NAME gui.smoke_3d_wire
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/thin_wire_dipole.json --view 3d
                   --smoke-test 40 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d_wire.png)
  set_tests_properties(gui.smoke_3d gui.smoke_3d_wire PROPERTIES LABELS "gui" TIMEOUT 600)
  add_test(NAME gui.smoke_timeline
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1600x900 --review 0.4
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_timeline.png)
  set_tests_properties(gui.smoke_timeline PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the timeline row close up: live, and reviewing a recorded frame, wide and narrow
  add_test(NAME gui.smoke_timeline_row
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1600x900
                   --timeline-shot ${CMAKE_BINARY_DIR}/smoke_timeline_row.png)
  add_test(NAME gui.smoke_timeline_row_review
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1600x900 --review 0.4
                   --timeline-shot ${CMAKE_BINARY_DIR}/smoke_timeline_row_review.png)
  add_test(NAME gui.smoke_timeline_row_narrow
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1024x640
                   --timeline-shot ${CMAKE_BINARY_DIR}/smoke_timeline_row_narrow.png)
  # the loop (25 to 75 %) and three markers on the track, replaying at 40 %
  add_test(NAME gui.smoke_timeline_row_marks
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1600x900 --review 0.4
                   --timeline-marks
                   --timeline-shot ${CMAKE_BINARY_DIR}/smoke_timeline_row_marks.png)
  set_tests_properties(gui.smoke_timeline_row gui.smoke_timeline_row_review
                       gui.smoke_timeline_row_marks
                       gui.smoke_timeline_row_narrow PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the 3D view's bottom band: the timeline, the volume's colour bar and its labels, and the
  # navigation hint on its own row never drawn over one another (hem --draw-check-here); and
  # the toolbar's glass over a PEC plate close up
  add_test(NAME gui.overlap_3d
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1600x900 --view 3d --volume iso
                   --draw-check-here --screenshot ${CMAKE_BINARY_DIR}/smoke_overlap_3d.png)
  add_test(NAME gui.overlap_3d_narrow
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 900x700 --view 3d --volume iso
                   --draw-check-here --screenshot ${CMAKE_BINARY_DIR}/smoke_overlap_3d_narrow.png)
  add_test(NAME gui.smoke_3d_toolbar_zoomed
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1600x900 --view 3d --zoom3d 9
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d_toolbar_zoomed.png)
  # the 3D view's navigation (the gizmo and its column) never reaches out of the view or over
  # the timeline (a11y_check_regions), and every control in it is named, in Tab order and big
  # enough: narrow windows and interface sizes from 75 % to 200 %, where the gizmo shrinks and
  # the column goes to smaller buttons, then two columns
  foreach(case 1024x640:75 1024x640:100 1280x800:100 1440x900:125 1536x960:150
               1600x900:175 2048x1280:200)
    string(REPLACE ":" ";" _c ${case})
    list(GET _c 0 _size)
    list(GET _c 1 _pct)
    add_test(NAME gui.a11y_3d_${_size}_${_pct}
             COMMAND hem --a11y-test --smoke-steps 2 --view 3d --size ${_size} --ui-size ${_pct})
    set_tests_properties(gui.a11y_3d_${_size}_${_pct} PROPERTIES LABELS "gui" TIMEOUT 900
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  endforeach()
  # the controls as vector shapes, close up, at 75 % to 200 % (DESIGN.md, "Rendering the
  # interface"): the run buttons, the switches, the scrubber
  foreach(pct 75 100 150 200)
    add_test(NAME gui.smoke_controls_${pct}
             COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1920x1080 --view 3d
                     --ui-size ${pct} --controls-shot ${CMAKE_BINARY_DIR}/smoke_controls_${pct})
    set_tests_properties(gui.smoke_controls_${pct} PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  endforeach()
  # the playback bar after a run: in 3D, the slice, 3D, the slice, on another plane (with
  # Recorded plane) and back; the switches don't move the plane (hem --timeline-views-test)
  add_test(NAME gui.timeline_views
           COMMAND hem --smoke-test 100 --smoke-steps 60 --size 1600x900 --timeline-views-test)
  set_tests_properties(gui.timeline_views PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the 3D view's navigation (DESIGN.md, "3D view navigation"): the Volume popover open; the
  # top view in orthographic; a narrow window; twice the display scale; and the gizmo and its
  # column driven by a scripted pointer (each end, the flip, a drag, Orthographic), at once
  # under reduce motion, at 1x, narrow, 200 % and 2x
  add_test(NAME gui.smoke_3d_volume_menu
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1280x800 --view 3d --volume-menu
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d_volume_menu.png)
  add_test(NAME gui.smoke_3d_top_ortho
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/stl_corner_reflector.json --view 3d --look +z
                   --ortho --smoke-test 40 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d_top_ortho.png)
  add_test(NAME gui.smoke_3d_narrow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/stl_corner_reflector.json --view 3d
                   --smoke-test 40 --smoke-steps 6 --size 900x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d_narrow.png)
  add_test(NAME gui.smoke_3d_2x
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/stl_corner_reflector.json --view 3d
                   --smoke-test 40 --smoke-steps 6 --size 1600x900 --scale 2
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_3d_2x.png)
  # the Sketch view by a scripted pointer: a rectangle drawn, constrained to fully defined, a
  # conflict shown and undone (hem --sketch-test)
  add_test(NAME gui.sketcher
           COMMAND hem --smoke-test 90 --smoke-steps 2 --size 1600x900 --sketch-test
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_sketcher.png)
  set_tests_properties(gui.sketcher PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  foreach(case 1600x900:100:1 900x640:100:1 1600x900:200:1 1600x900:100:2)
    string(REPLACE ":" ";" _c ${case})
    list(GET _c 0 _size)
    list(GET _c 1 _pct)
    list(GET _c 2 _scale)
    add_test(NAME gui.gizmo_${_size}_${_pct}_${_scale}x
             COMMAND hem --view 3d --smoke-test 90 --smoke-steps 2 --size ${_size}
                     --ui-size ${_pct} --scale ${_scale} --reduce-motion --gizmo-test)
    set_tests_properties(gui.gizmo_${_size}_${_pct}_${_scale}x PROPERTIES LABELS "gui"
                         TIMEOUT 600 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  endforeach()
  set_tests_properties(gui.overlap_3d gui.overlap_3d_narrow gui.smoke_3d_toolbar_zoomed
                       gui.smoke_3d_volume_menu gui.smoke_3d_top_ortho gui.smoke_3d_narrow
                       gui.smoke_3d_2x PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # focus on the working area and back (DESIGN.md, "Layout"): the button left of the view
  # tabs clicked by a scripted pointer, the View menu's item and Cmd/Ctrl+Shift+F, each twice,
  # in the slice, 3D and a results view; from every panel hidden (an older prefs.txt), and
  # prefs.txt saved in the mode keeping the panels' states (each its own config folder)
  foreach(view slice 3d photons)
    set(_name gui.focus_toggle_${view})
    if(view STREQUAL "slice")
      set(_name gui.focus_toggle)
    endif()
    add_test(NAME ${_name}
             COMMAND hem --smoke-test 140 --smoke-steps 2 --size 1600x900 --view ${view}
                     --focus-toggle-test)
    set_tests_properties(${_name} PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/focus-config-${view}")
  endforeach()
  # the smallest window the layout is made for, and a 150 % display scale
  add_test(NAME gui.smoke_narrow
           COMMAND hem --smoke-test 90 --smoke-steps 6 --size 1024x640 --review 0.4
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_narrow.png)
  add_test(NAME gui.smoke_hidpi
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/stl_corner_reflector.json --view 3d
                   --smoke-test 60 --smoke-steps 6 --size 1600x1000 --scale 1.5
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_hidpi.png)
  set_tests_properties(gui.smoke_narrow gui.smoke_hidpi PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # light as particles: the double slit's photons, built up on the detector
  add_test(NAME gui.smoke_photons
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/double_slit.json --view photons
                   --smoke-test 100 --smoke-steps 25 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_photons.png)
  add_test(NAME gui.smoke_photons_narrow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/double_slit.json --view photons
                   --smoke-test 100 --smoke-steps 25 --size 1024x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_photons_narrow.png)
  set_tests_properties(gui.smoke_photons gui.smoke_photons_narrow PROPERTIES LABELS "gui"
                       TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # sound: the heated duct's world runs in the app; its probe's pressure, spectrum and room
  # acoustics in the Sound view
  add_test(NAME gui.smoke_sound
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/acoustics_heated_duct.json --view sound
                   --smoke-test 90 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_sound.png)
  add_test(NAME gui.smoke_sound_narrow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/acoustics_heated_duct.json --view sound
                   --smoke-test 90 --size 1024x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_sound_narrow.png)
  set_tests_properties(gui.smoke_sound gui.smoke_sound_narrow PROPERTIES LABELS "gui"
                       TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # flow: the cylinder's world runs in the app; speed on the plane with arrows, the forces
  add_test(NAME gui.smoke_flow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/fluid_cylinder.json --view flow
                   --smoke-test 90 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_flow.png)
  add_test(NAME gui.smoke_flow_narrow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/fluid_cylinder.json --view flow
                   --smoke-test 90 --size 1024x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_flow_narrow.png)
  set_tests_properties(gui.smoke_flow gui.smoke_flow_narrow PROPERTIES LABELS "gui"
                       TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # structures: the bracket's statics on its deformed shape with the report; the plate's
  # modes (the frequency list and the mode picker) in the smallest window
  add_test(NAME gui.smoke_struct
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/struct_bracket.json --view structures
                   --smoke-test 60 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_struct.png)
  add_test(NAME gui.smoke_struct_modes_narrow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/struct_plate_modes.json --view structures
                   --smoke-test 60 --size 1024x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_struct_modes_narrow.png)
  set_tests_properties(gui.smoke_struct gui.smoke_struct_modes_narrow PROPERTIES LABELS "gui"
                       TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_checks
           COMMAND hem ${CMAKE_CURRENT_SOURCE_DIR}/gui/needs_fixes.json --smoke-test 20
                   --size 1600x900 --screenshot ${CMAKE_BINARY_DIR}/smoke_checks.png)
  set_tests_properties(gui.smoke_checks PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_start
           COMMAND hem --start --smoke-test 20 --size 1600x900 --brand-check --glass-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_start.png)
  set_tests_properties(gui.smoke_start PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the welcome screen's background under the page's glass (DESIGN.md, "Start screen"): its
  # lights halfway through their drift, and the same page held still under Reduce Motion; then
  # the frames drawn while it moves (at most 15 a second) and while it is still (idle)
  add_test(NAME gui.smoke_start_glass
           COMMAND hem --start --smoke-test 20 --size 1600x900 --brand-check --welcome-time 16
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_start_glass.png)
  add_test(NAME gui.smoke_start_reduced
           COMMAND hem --start --smoke-test 20 --size 1600x900 --brand-check --reduce-motion
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_start_reduced.png)
  add_test(NAME gui.idle_welcome
           COMMAND hem --start --idle-test 3 --welcome-motion --size 1600x900)
  add_test(NAME gui.idle_welcome_reduced
           COMMAND hem --start --idle-test 3 --welcome-motion --reduce-motion --size 1600x900)
  set_tests_properties(gui.smoke_start_glass gui.smoke_start_reduced gui.idle_welcome
                       gui.idle_welcome_reduced PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # menus and sheets: File with its Export submenu, Display with Component at the smallest
  # window, Insert, View and Display (group captions), the keyboard shortcuts sheet and the
  # command palette (all commands, and a search)
  add_test(NAME gui.smoke_menu
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --menu file:export
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_menu.png)
  add_test(NAME gui.smoke_menu_narrow
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1024x640 --menu display:component
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_menu_narrow.png)
  add_test(NAME gui.smoke_menu_insert
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --menu insert
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_menu_insert.png)
  add_test(NAME gui.smoke_menu_view
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --menu view
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_menu_view.png)
  add_test(NAME gui.smoke_menu_display
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --menu display:volume
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_menu_display.png)
  # context menus (right click): an object in the 3D view, and a scene tree row
  add_test(NAME gui.smoke_context_object
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --view 3d --context object
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_context_object.png)
  add_test(NAME gui.smoke_context_tree
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --context tree
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_context_tree.png)
  add_test(NAME gui.smoke_context_slice
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --context slice
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_context_slice.png)
  add_test(NAME gui.smoke_palette
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet palette
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_palette.png)
  # the one keymap (DESIGN.md "One tool, not a bundle", rule B.5): no tool's shortcut clashes
  # with a menu key or another tool's in a context
  add_test(NAME gui.keymap_clash COMMAND hem --smoke-test 6 --size 1280x800 --keymap-check)
  set_tests_properties(gui.keymap_clash PROPERTIES LABELS "gui" TIMEOUT 300
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # File > New project: the question with its kinds of project
  add_test(NAME gui.smoke_new_project
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet new_project
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_new_project.png)
  set_tests_properties(gui.smoke_new_project PROPERTIES LABELS "gui" TIMEOUT 300
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_palette_search
           COMMAND hem --smoke-test 20 --size 1024x640 --sheet palette:volume
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_palette_search.png)
  # the Settings sheet and the editors of every kind of scene item (inserted into the demo)
  # projects (docs/hem-format.md): a paused run opened and resumed, a recording replayed, the
  # recovery dialog, Settings > Projects, the welcome screen's recent projects with their
  # state and actions, and the recording budget under Run; each writes a screenshot
  add_test(NAME gui.projects_setup
           COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:hem-cli>
                   -DEXAMPLES=${CMAKE_SOURCE_DIR}/examples -DOUT=${CMAKE_BINARY_DIR}/gui_projects
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/gui_projects_setup.cmake)
  set_tests_properties(gui.projects_setup PROPERTIES LABELS "gui" TIMEOUT 600
                       FIXTURES_SETUP gui_projects)
  set(_gp ${CMAKE_BINARY_DIR}/gui_projects)
  function(hem_gui_project name config expect)
    add_test(NAME gui.${name}
             COMMAND ${CMAKE_COMMAND} -DHEM=$<TARGET_FILE:hem> -DCONFIG=${_gp}/${config}
                     -DSHOT=${CMAKE_BINARY_DIR}/smoke_${name}.png "-DEXPECT=${expect}"
                     "-DARGS=${ARGN}" -P ${CMAKE_CURRENT_SOURCE_DIR}/gui_project.cmake)
    set_tests_properties(gui.${name} PROPERTIES LABELS "gui" TIMEOUT 600
                         FIXTURES_REQUIRED gui_projects)
  endfunction()
  hem_gui_project(project_open cfg_plain "the run is back at step 300"
                  ${_gp}/projects/paused.hem --smoke-test 30 --smoke-steps 0 --size 1600x900)
  hem_gui_project(project_resume cfg_plain "the run is back at step 300"
                  ${_gp}/projects/paused.hem --open-mode resume --smoke-test 40
                  --smoke-steps 6 --size 1600x900)
  hem_gui_project(project_replay cfg_plain "25 recorded frames"
                  ${_gp}/projects/replay.hem --open-mode replay --smoke-test 60 --smoke-steps 0
                  --size 1600x900)
  hem_gui_project(project_recovery cfg_recovery "recovery: .* is waiting"
                  --offer-recovery --smoke-test 30 --smoke-steps 0 --size 1600x900)
  hem_gui_project(settings_projects cfg_plain ""
                  --smoke-test 20 --size 1600x900 --sheet settings:4)
  hem_gui_project(recent_projects cfg_recent ""
                  --start --smoke-test 20 --size 1600x900)
  hem_gui_project(recent_projects_narrow cfg_recent ""
                  --start --smoke-test 20 --size 1024x640)
  hem_gui_project(recording_budget cfg_plain ""
                  ${_gp}/projects/cavity.hem --smoke-test 20 --smoke-steps 0 --size 1600x900)
  # a scene naming a mesh file outside its folder (docs/scene-format.md, "Security"): the
  # "Load mesh files from outside the folder?" dialog asks (its screenshot), and Enter, the
  # default, opens the scene without that mesh
  set(_mo ${CMAKE_CURRENT_SOURCE_DIR}/data/mesh_outside/doc/scene.json)
  hem_gui_project(mesh_dialog cfg_plain "names mesh files outside its folder: .*part\\.stl"
                  ${_mo} --smoke-test 20 --smoke-steps 0 --size 1600x900)
  hem_gui_project(mesh_dialog_narrow cfg_plain "names mesh files outside its folder"
                  ${_mo} --smoke-test 20 --smoke-steps 0 --size 900x640)
  hem_gui_project(mesh_dialog_default cfg_plain
                  "opened without 1 mesh object whose files are outside its folder"
                  ${_mo} --dialog-default --smoke-test 40 --smoke-steps 2 --size 1600x900)
  add_test(NAME gui.smoke_settings
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet settings:3 --glass-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_settings.png)
  foreach(item plane_wave port monitor photon_detector far_field)
    add_test(NAME gui.smoke_edit_${item}
             COMMAND hem --smoke-test 20 --smoke-steps 2 --size 1600x1000 --insert ${item}
                     --layout 360,360,132,0.34
                     --screenshot ${CMAKE_BINARY_DIR}/smoke_edit_${item}.png)
    set_tests_properties(gui.smoke_edit_${item} PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  endforeach()
  add_test(NAME gui.smoke_edit_boundaries
           COMMAND hem --smoke-test 20 --smoke-steps 2 --size 1600x1000 --select boundaries
                   --layout 360,360,132,0.34
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_edit_boundaries.png)
  add_test(NAME gui.smoke_edit_material
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/nano_gold_sphere.json --smoke-test 20
                   --smoke-steps 2 --size 1600x1000 --select material:2
                   --layout 360,360,132,0.34
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_edit_material.png)
  set_tests_properties(gui.smoke_settings gui.smoke_edit_boundaries gui.smoke_edit_material
                       PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # view windows: a second working area in 3D beside the main window's slice, the log and the
  # Scene panel moved to their own windows (both windows' pictures are kept)
  add_test(NAME gui.smoke_window_view
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1600x900 --window view:3d
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_window_main.png
                   --window-screenshot ${CMAKE_BINARY_DIR}/smoke_window_3d.png)
  add_test(NAME gui.smoke_window_log
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --window log
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_window_nolog.png
                   --window-screenshot ${CMAKE_BINARY_DIR}/smoke_window_log.png)
  add_test(NAME gui.smoke_window_scene
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --window scene
                   --select object:0
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_window_noscene.png
                   --window-screenshot ${CMAKE_BINARY_DIR}/smoke_window_scene.png)
  set_tests_properties(gui.smoke_window_view gui.smoke_window_log gui.smoke_window_scene
                       PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_shortcuts
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet shortcuts
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_shortcuts.png)
  add_test(NAME gui.smoke_validation
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet validation
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_validation.png)
  set_tests_properties(gui.smoke_validation PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_about
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet about --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_about.png)
  set_tests_properties(gui.smoke_about PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # glass drawn solid, as under the system's Reduce Transparency or Increase Contrast, and
  # with Reduce Motion (DESIGN.md, "Glass", rule (c))
  # the adaptive tint: glass over the bright running field, over the 3D view and over dark
  # chrome (DESIGN.md, "Glass": the tint follows the brightest backdrop under each container)
  # a Slice drag during a run: frame times against the same run without the drag; fails when
  # the drag's p95 is over 33 ms and 1.5 times the running baseline (main_app.c, drag_time);
  # the _before run reports the same without the drag's frame budget, for comparison
  # the playback bar's last control, Focus on the working area, is drawn inside the bar in
  # every state (recorded plane, another plane, replaying, in and out of focus mode), at
  # window widths 900 to 2560 and scales 1x to 2x, in the slice and the 3D view; and nothing
  # is checked where a view has no bar (photons)
  foreach(case 900x640:1 1280x800:1 1600x900:1 2560x1440:1 900x640:1.5 1600x900:1.5 1280x800:2
               1600x900:2)
    string(REPLACE ":" ";" _c ${case})
    list(GET _c 0 _size)
    list(GET _c 1 _scale)
    foreach(view slice 3d)
      add_test(NAME gui.timeline_button_${view}_${_size}_${_scale}x
               COMMAND hem --smoke-test 150 --smoke-steps 6 --size ${_size} --scale ${_scale}
                       --view ${view} --timeline-button-check)
      set_tests_properties(gui.timeline_button_${view}_${_size}_${_scale}x PROPERTIES LABELS
                           "gui" TIMEOUT 600 ENVIRONMENT
                           "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    endforeach()
  endforeach()
  # full screen in and out three times (the last in focus mode), in the slice and the 3D
  # view: each change must come within 10 s and frames go on (a hang hits the time limit)
  foreach(view slice 3d)
    add_test(NAME gui.fullscreen_${view}
             COMMAND hem --smoke-test 1500 --smoke-steps 2 --size 1280x800 --view ${view}
                     --fullscreen-test)
    set_tests_properties(gui.fullscreen_${view} PROPERTIES LABELS "gui" TIMEOUT 300
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  endforeach()
  add_test(NAME gui.timeline_button_photons
           COMMAND hem --smoke-test 150 --smoke-steps 6 --size 1600x900 --view photons
                   --timeline-button-check)
  set_tests_properties(gui.timeline_button_photons PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.slice_drag
           COMMAND hem --smoke-test 260 --drag-slice --size 1600x900)
  # the glass's frame cost: the same timing in the slice and the 3D view, glass on and drawn
  # solid (DESIGN.md, "Glass", Cost)
  add_test(NAME gui.glass_cost_slice COMMAND hem --smoke-test 260 --drag-slice --size 1600x900)
  add_test(NAME gui.glass_cost_slice_solid
           COMMAND hem --smoke-test 260 --drag-slice --size 1600x900 --reduce-transparency)
  add_test(NAME gui.glass_cost_3d
           COMMAND hem --smoke-test 260 --drag-slice --size 1600x900 --view 3d)
  add_test(NAME gui.glass_cost_3d_solid
           COMMAND hem --smoke-test 260 --drag-slice --size 1600x900 --view 3d
                   --reduce-transparency)
  set_tests_properties(gui.glass_cost_slice gui.glass_cost_slice_solid gui.glass_cost_3d
                       gui.glass_cost_3d_solid PROPERTIES LABELS "gui" TIMEOUT 1200
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.slice_drag_before
           COMMAND hem --smoke-test 260 --drag-slice --no-drag-budget --size 1600x900)
  set_tests_properties(gui.slice_drag gui.slice_drag_before PROPERTIES LABELS "gui" TIMEOUT 1200
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_glass_field
           COMMAND hem --smoke-test 60 --smoke-steps 40 --size 1600x900 --context slice
                   --glass-check --screenshot ${CMAKE_BINARY_DIR}/smoke_glass_field.png)
  add_test(NAME gui.smoke_glass_3d
           COMMAND hem --smoke-test 60 --smoke-steps 20 --size 1600x900 --view 3d
                   --menu display:component
                   --glass-check --screenshot ${CMAKE_BINARY_DIR}/smoke_glass_3d.png)
  add_test(NAME gui.smoke_glass_dark
           COMMAND hem --smoke-test 30 --size 1600x900 --menu file
                   --glass-check --screenshot ${CMAKE_BINARY_DIR}/smoke_glass_dark.png)
  set_tests_properties(gui.smoke_glass_field gui.smoke_glass_3d gui.smoke_glass_dark PROPERTIES
                       LABELS "gui" TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_menu_solid
           COMMAND hem --smoke-test 30 --smoke-steps 6 --size 1600x900 --menu file:export
                   --reduce-transparency --reduce-motion
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_menu_solid.png)
  add_test(NAME gui.smoke_about_solid
           COMMAND hem --smoke-test 20 --size 1600x900 --sheet about --increase-contrast
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_about_solid.png)
  set_tests_properties(gui.smoke_menu_solid gui.smoke_about_solid PROPERTIES LABELS "gui"
                       TIMEOUT 600 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # glass menus and sheets at desktop sizes: the smallest window (1024 x 640), 1920 x 1080 at
  # 1x and 2x, and 200 % text (WCAG 2.2 1.4.4, 1.4.10): nothing clipped or overlapping
  foreach(size small fhd fhd2x)
    if(size STREQUAL "small")
      set(_args --size 1024x640)
    elseif(size STREQUAL "fhd")
      set(_args --size 1920x1080)
    else()
      set(_args --size 1920x1080 --scale 2)
    endif()
    add_test(NAME gui.smoke_menu_${size}
             COMMAND hem --smoke-test 30 --smoke-steps 6 ${_args} --menu file:export
                     --screenshot ${CMAKE_BINARY_DIR}/smoke_menu_${size}.png)
    add_test(NAME gui.smoke_settings_${size}
             COMMAND hem --smoke-test 20 ${_args} --sheet settings:1
                     --screenshot ${CMAKE_BINARY_DIR}/smoke_settings_${size}.png)
    add_test(NAME gui.smoke_about_${size}
             COMMAND hem --smoke-test 20 ${_args} --sheet about
                     --screenshot ${CMAKE_BINARY_DIR}/smoke_about_${size}.png)
    add_test(NAME gui.a11y_${size} COMMAND hem --a11y-test --smoke-steps 2 ${_args})
    set_tests_properties(gui.smoke_menu_${size} gui.smoke_settings_${size}
                         gui.smoke_about_${size} gui.a11y_${size} PROPERTIES LABELS "gui"
                         TIMEOUT 900
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  endforeach()
  # adaptive size on simulated monitors (HEM_SCREEN: mode, physical mm and the system's
  # scale), each with its screenshot and the keyboard walk at 200 % text: a 13 in laptop, 24,
  # 27 and 32 in desktops (DESIGN.md, "Adaptive size")
  foreach(screen laptop13 desk24 desk27 desk32_15 desk32_2)
    if(screen STREQUAL "laptop13")
      set(_size 2560x1600)
      set(_env "HEM_SCREEN=2560x1600:286x179:2")
    elseif(screen STREQUAL "desk24")
      set(_size 1920x1080)
      set(_env "HEM_SCREEN=1920x1080:531x299:1")
    elseif(screen STREQUAL "desk27")
      set(_size 2560x1440)
      set(_env "HEM_SCREEN=2560x1440:597x336:1")
    elseif(screen STREQUAL "desk32_15")
      set(_size 3840x2160)
      set(_env "HEM_SCREEN=3840x2160:708x399:1.5")
    else()
      set(_size 3840x2160)
      set(_env "HEM_SCREEN=3840x2160:708x399:2")
    endif()
    add_test(NAME gui.smoke_screen_${screen}
             COMMAND hem --smoke-test 30 --smoke-steps 6 --size ${_size}
                     --screenshot ${CMAKE_BINARY_DIR}/smoke_screen_${screen}.png)
    add_test(NAME gui.smoke_screen_${screen}_comfortable
             COMMAND hem --smoke-test 30 --smoke-steps 6 --size ${_size} --ui-size comfortable
                     --screenshot ${CMAKE_BINARY_DIR}/smoke_screen_${screen}_comfortable.png)
    add_test(NAME gui.a11y_size_${screen}
             COMMAND hem --a11y-test --smoke-steps 2 --size ${_size} --ui-size 200)
    set_tests_properties(gui.smoke_screen_${screen} gui.smoke_screen_${screen}_comfortable
                         gui.a11y_size_${screen} PROPERTIES
                         LABELS "gui" TIMEOUT 1800
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config;${_env}")
  endforeach()
  # Settings > Appearance: drag the Interface size slider (the window rescales under the
  # pointer), let go, pick Off in the Glass menu, drag the slider back, then Cmd/Ctrl + and -
  # with the sheet open; each must take effect (hem --size-slider-test)
  add_test(NAME gui.size_slider
           COMMAND hem --size-slider-test --size 1600x900 --screenshot ${CMAKE_BINARY_DIR}/smoke_size_slider.png)
  # the same with the welcome screen behind the sheet, from a size other than 100 %
  add_test(NAME gui.size_slider_welcome
           COMMAND hem --start --ui-size 85 --size-slider-test --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_size_slider_welcome.png)
  set_tests_properties(gui.size_slider gui.size_slider_welcome PROPERTIES LABELS "gui"
                       TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_settings_200
           COMMAND hem --smoke-test 20 --size 1600x900 --ui-size 200 --sheet settings:1
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_settings_200.png)
  # 200 % in the smallest window the layout supports: 1024 x 640 logical px, so 2048 x 1280
  # framebuffer px at 200 % (the window can't be made smaller at that size)
  add_test(NAME gui.a11y_small_200
           COMMAND hem --a11y-test --smoke-steps 2 --size 2048x1280 --ui-size 200)
  set_tests_properties(gui.smoke_settings_200 gui.a11y_small_200 PROPERTIES LABELS "gui"
                       TIMEOUT 900 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the HARCORP wordmark at 200 %: the welcome screen's header and the About sheet
  add_test(NAME gui.smoke_start_2x
           COMMAND hem --start --smoke-test 20 --size 1920x1080 --scale 2 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_start_2x.png)
  add_test(NAME gui.smoke_about_2x
           COMMAND hem --smoke-test 20 --size 1920x1080 --scale 2 --sheet about --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_about_2x.png)
  set_tests_properties(gui.smoke_start_2x gui.smoke_about_2x PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the HARCORP wordmark at other desktop sizes, display scales and the largest text size:
  # each run checks its size (never under 16 logical px), room and overlap (--brand-check)
  add_test(NAME gui.brand_start_720
           COMMAND hem --start --size 1280x720 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_720.png)
  add_test(NAME gui.brand_start_900
           COMMAND hem --start --size 1440x900 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_900.png)
  add_test(NAME gui.brand_start_1440
           COMMAND hem --start --size 2560x1440 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_1440.png)
  add_test(NAME gui.brand_start_2160
           COMMAND hem --start --size 3840x2160 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_2160.png)
  add_test(NAME gui.brand_start_min_2x
           COMMAND hem --start --size 2048x1280 --scale 2 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_min_2x.png)
  add_test(NAME gui.brand_start_3x
           COMMAND hem --start --size 3840x2160 --scale 3 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_3x.png)
  add_test(NAME gui.brand_start_text200
           COMMAND hem --start --size 1920x1080 --ui-size 200 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_start_text200.png)
  add_test(NAME gui.brand_about_720
           COMMAND hem --sheet about --size 1280x720 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_about_720.png)
  add_test(NAME gui.brand_about_2160
           COMMAND hem --sheet about --size 3840x2160 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_about_2160.png)
  add_test(NAME gui.brand_about_3x
           COMMAND hem --sheet about --size 3840x2160 --scale 3 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_about_3x.png)
  add_test(NAME gui.brand_about_text200
           COMMAND hem --sheet about --size 1920x1080 --ui-size 200 --smoke-test 20 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/brand_about_text200.png)
  set_tests_properties(gui.brand_start_720 gui.brand_start_900 gui.brand_start_1440
                       gui.brand_start_2160 gui.brand_start_min_2x gui.brand_start_3x
                       gui.brand_start_text200 gui.brand_about_720 gui.brand_about_2160
                       gui.brand_about_3x gui.brand_about_text200
                       PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  add_test(NAME gui.smoke_start_narrow
           COMMAND hem --start --smoke-test 20 --size 1024x640 --brand-check
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_start_narrow.png)
  # a 600 nm domain with 5 nm cells: rulers, readouts and editors in nm, THz and fs
  add_test(NAME gui.smoke_nano
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/nano_gold_sphere.json --smoke-test 60
                   --smoke-steps 8 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_nano.png)
  set_tests_properties(gui.smoke_nano PROPERTIES LABELS "gui" TIMEOUT 900)
  # charged particles: the electron beam crossing the cavity on the XZ slice and in 3D
  add_test(NAME gui.smoke_particles
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/electron_beam_cavity.json --plane y
                   --layout 320,380,120,0.55,0.3
                   --smoke-test 80 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_particles.png)
  add_test(NAME gui.smoke_particles_3d
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/electron_beam_cavity.json --view 3d
                   --smoke-test 80 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_particles_3d.png)
  set_tests_properties(gui.smoke_particles gui.smoke_particles_3d PROPERTIES LABELS "gui"
                       TIMEOUT 900 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # the field as a volume in 3D: a cloud over the demo, isosurfaces of a radiating dipole,
  # and cloud plus isosurfaces with the geometry in x-ray
  add_test(NAME gui.smoke_volume
           COMMAND hem --view 3d --volume cloud --smoke-test 60 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_volume.png)
  add_test(NAME gui.smoke_volume_iso
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/dipole_freespace.json --view 3d --volume iso
                   --smoke-test 60 --smoke-steps 4 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_volume_iso.png)
  add_test(NAME gui.smoke_volume_xray
           COMMAND hem --view 3d --volume both --xray --smoke-test 60 --smoke-steps 6
                   --size 1600x900 --screenshot ${CMAKE_BINARY_DIR}/smoke_volume_xray.png)
  set_tests_properties(gui.smoke_volume gui.smoke_volume_iso gui.smoke_volume_xray PROPERTIES
                       LABELS "gui" TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # trackpad navigation: a scripted pinch about a point right of centre, then a two-finger
  # scroll, in the slice view (pan, zoom about the pointer) and in 3D (orbit)
  add_test(NAME gui.smoke_trackpad
           COMMAND hem --gesture trackpad --smoke-test 60 --smoke-steps 6 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_trackpad.png)
  add_test(NAME gui.smoke_trackpad_3d
           COMMAND hem --view 3d --gesture trackpad --smoke-test 60 --smoke-steps 6
                   --size 1600x900 --screenshot ${CMAKE_BINARY_DIR}/smoke_trackpad_3d.png)
  set_tests_properties(gui.smoke_trackpad gui.smoke_trackpad_3d PROPERTIES LABELS "gui"
                       TIMEOUT 600 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # layout: resized panels (narrow left column, tall log, uneven splits), the working area
  # maximised, and a short window where the side columns scroll
  add_test(NAME gui.smoke_layout
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1600x900
                   --layout 240,460,280,0.35,0.7 --screenshot ${CMAKE_BINARY_DIR}/smoke_layout.png)
  add_test(NAME gui.smoke_focus
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1600x900 --focus
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_focus.png)
  add_test(NAME gui.smoke_short
           COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1440x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_short.png)
  set_tests_properties(gui.smoke_layout gui.smoke_focus gui.smoke_short PROPERTIES LABELS "gui"
                       TIMEOUT 600 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # accessibility (WCAG 2.2 criteria, DESIGN.md "Accessibility"): Tab round the window, a
  # sheet and a dialog; focus visible and not obscured, order, target size, colour, labels.
  # The same at a 200 % interface size on a 1920 x 1080 screen (1.4.4 resize text).
  add_test(NAME gui.a11y
           COMMAND hem --a11y-test --smoke-steps 2 --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_a11y.png)
  add_test(NAME gui.a11y_size
           COMMAND hem --a11y-test --smoke-steps 2 --size 1920x1080 --ui-size 200
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_a11y_size.png)
  # the same over the Flow view, with the cylinder's world running
  add_test(NAME gui.a11y_flow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/fluid_cylinder.json --view flow
                   --a11y-test --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_a11y_flow.png)
  # ... over the Structures view's controls (a modal analysis: the mode picker too)
  add_test(NAME gui.a11y_struct
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/struct_plate_modes.json --view structures
                   --a11y-test --size 1600x900
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_a11y_struct.png)
  # ... and in a narrow window, where the view tabs wrap into two rows: the Tab order still
  # reads the focus button and both rows of tabs before the view's own controls (2.4.3)
  add_test(NAME gui.a11y_struct_narrow
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/world/struct_plate_modes.json --view structures
                   --a11y-test --size 900x640
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_a11y_struct_narrow.png)
  # with a 3D view in a window of its own: that window's tree (4.1.2) and its 3D in words
  add_test(NAME gui.a11y_window
           COMMAND hem --a11y-test --smoke-steps 2 --size 1600x900 --window view:3d
                   --screenshot ${CMAKE_BINARY_DIR}/smoke_a11y_window.png)
  set_tests_properties(gui.a11y gui.a11y_size gui.a11y_flow gui.a11y_struct gui.a11y_struct_narrow
                       gui.a11y_window PROPERTIES LABELS "gui" TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  set_tests_properties(gui.smoke_menu gui.smoke_menu_narrow gui.smoke_menu_insert
                       gui.smoke_menu_view gui.smoke_menu_display gui.smoke_context_object
                       gui.smoke_context_tree gui.smoke_context_slice gui.smoke_palette
                       gui.smoke_palette_search gui.smoke_shortcuts
                       gui.smoke_start_narrow PROPERTIES LABELS "gui" TIMEOUT 600
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  # speed with particles shown (frames and steps per second in the log), and the frames
  # drawn while nothing happens
  add_test(NAME gui.perf_beam
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/electron_beam_cavity.json --plane y
                   --smoke-test 150 --smoke-steps 6 --size 1600x900)
  add_test(NAME gui.perf_plasma
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/plasma_slab.json
                   --smoke-test 150 --smoke-steps 6 --size 1600x900)
  add_test(NAME gui.idle COMMAND hem --idle-test 3 --size 1600x900)
  # a run at the app's own pace: frames drawn at most at the pacing rate (when the display is
  # faster), and the solver steps (DESIGN.md "Frame pacing during a run")
  add_test(NAME gui.run_pacing
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/demo_tactical.json --perf-run 4
                   --size 1600x900)
  # where a drawn frame's time goes: the profile is logged (DESIGN.md "Where a frame's time goes")
  add_test(NAME gui.frame_profile
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/demo_tactical.json --perf-run 2
                   --size 1600x900 --frame-profile)
  set_tests_properties(gui.frame_profile PROPERTIES PASS_REGULAR_EXPRESSION
                       "frame profile: +frame \\(start to start\\)")
  # frames over 50 ms with the modal tick firing in every wait for events (as the macOS
  # timer does in glfwPollEvents): the tick draws no frame of its own unless the loop is held
  add_test(NAME gui.frame_profile_modal
           COMMAND hem ${CMAKE_SOURCE_DIR}/examples/demo_tactical.json --perf-run 2
                   --size 1600x900 --frame-profile --modal-tick-probe)
  set_tests_properties(gui.frame_profile_modal PROPERTIES PASS_REGULAR_EXPRESSION
                       "perf run: 0 frames drawn by the modal tick" LABELS "gui" TIMEOUT 900
                       ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  set_tests_properties(gui.perf_beam gui.perf_plasma gui.idle gui.run_pacing gui.frame_profile PROPERTIES LABELS "gui"
                       TIMEOUT 900 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME gui.smoke_agent
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_smoke.py
                     $<TARGET_FILE:hem> ${CMAKE_BINARY_DIR}/smoke_agent.png)
    set_tests_properties(gui.smoke_agent PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the Structures view over the agent link (UI and MCP parity): its settings and the mode
    # shown through app_control (the mode an undoable edit of the scene), its controls in the
    # UI tree, a control used through app_ui_act
    add_test(NAME gui.agent_struct
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_struct.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/world/struct_plate_modes.json
                     ${CMAKE_BINARY_DIR}/smoke_agent_struct.png)
    set_tests_properties(gui.agent_struct PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the Sketcher over the agent link and the UI tree (DESIGN.md "Sketcher"): Edit sketch,
    # constraints from Properties to fully defined, a conflict shown and undone, Finish sketch;
    # a screenshot at 1x, 2x and in the narrow window
    foreach(case 1600x900:1:1x 1600x900:2:2x 1024x640:1:narrow)
      string(REPLACE ":" ";" _c ${case})
      list(GET _c 0 _size)
      list(GET _c 1 _scale)
      list(GET _c 2 _tag)
      add_test(NAME gui.agent_sketcher_${_tag}
               COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketcher.py
                       $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json
                       ${CMAKE_BINARY_DIR}/smoke_sketcher_${_tag}.png ${_size} ${_scale})
      set_tests_properties(gui.agent_sketcher_${_tag} PROPERTIES LABELS "gui" TIMEOUT 600
                           ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    endforeach()
    # starting a sketch is easy to find (DESIGN.md "Sketcher"): Modelling on opens the Design
    # group, the Sketch tab with no sketch open and its empty state, New sketch on XY, Insert >
    # New sketch, the Tools tab's New sketch, op_call sketch.create plus app_control view sketch
    # (and in a short window, where the Design group starts scrolled out of view)
    add_test(NAME gui.agent_sketch_start
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_start.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json)
    add_test(NAME gui.agent_sketch_start_narrow
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_start.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json
                     1024x640 1)
    # the Sketch view at extreme zoom with huge and tiny geometry: no frame over 250 ms
    add_test(NAME gui.agent_sketch_extremes
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_extremes.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json
                     1280x720 1)
    # the Sketch view's toolbar, typed values, Edit menu, dimensions and conflict card, at
    # the usual size and in a small window at twice the interface size (the bar folds the
    # constraints into a menu, the rail takes two columns)
    add_test(NAME gui.agent_sketch_toolbar
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_toolbar.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json)
    add_test(NAME gui.agent_sketch_toolbar_narrow
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_toolbar.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json
                     1024x640 2)
    # direct manipulation, the right-click menu, the grid, the first-use tip and the Tools
    # tab's groups; smoothness with the run going; keyboards and screen readers
    foreach(_t direct smooth a11y)
      add_test(NAME gui.agent_sketch_${_t}
               COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_${_t}.py
                       $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json)
    endforeach()
    add_test(NAME gui.agent_sketch_a11y_narrow
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_sketch_a11y.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/dielectric_sphere.json
                     1024x640 2)
    set_tests_properties(gui.agent_sketch_start gui.agent_sketch_start_narrow
                         gui.agent_sketch_direct gui.agent_sketch_smooth gui.agent_sketch_a11y
                         gui.agent_sketch_a11y_narrow
                         gui.agent_sketch_toolbar gui.agent_sketch_toolbar_narrow
                         gui.agent_sketch_extremes PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the UI tree over MCP with screen-reader support off (the flag, then the environment
    # variable): read it, act on a switch and a value field, open and close Settings
    add_test(NAME gui.agent_ui_tree
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_ui_tree.py
                     $<TARGET_FILE:hem> flag)
    add_test(NAME gui.agent_ui_tree_env
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_ui_tree.py
                     $<TARGET_FILE:hem> env)
    set_tests_properties(gui.agent_ui_tree gui.agent_ui_tree_env PROPERTIES LABELS "gui"
                         TIMEOUT 600 ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # project capabilities (PLAN.md 12g.1 to 12g.3): MCP and app parity, nothing of a turned-off
    # capability in the UI tree or the menus, and the command search turning one on
    foreach(mode mcp off search tools layouts home new)
      set(name gui.capabilities_mcp)
      if(mode STREQUAL "layouts")
        set(name gui.layout_presets)
      elseif(mode STREQUAL "tools")
        set(name gui.tools_panel)
      elseif(mode STREQUAL "new")
        set(name gui.new_project)
      elseif(mode STREQUAL "home")
        set(name gui.capabilities_page)
      elseif(mode STREQUAL "off")
        set(name gui.capability_off)
      elseif(mode STREQUAL "search")
        set(name gui.search_disabled_tool)
      endif()
      add_test(NAME ${name}
               COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/capabilities.py
                       $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples ${mode})
      set_tests_properties(${name} PROPERTIES LABELS "gui" TIMEOUT 600
                           ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/capabilities-config-${mode};HEM_SHOT_DIR=${CMAKE_BINARY_DIR}")
    endforeach()
    # menu items picked through the menus do what they say (View > Structures, 3D,
    # Orthographic, Ground grid: their numbers once ran into the Open recent range)
    add_test(NAME gui.menu_actions
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/menu_actions.py
                     $<TARGET_FILE:hem> ${CMAKE_SOURCE_DIR}/examples/world/struct_plate_modes.json)
    set_tests_properties(gui.menu_actions PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/menu-actions-config")
    # the Slice slider dragged by the pointer on YZ, XZ and XY, in the slice and the 3D
    # view: it follows the pointer to the cell, the playback bar stays, and no plane drags
    # slower than XY (tests/gui/slice_drag_planes.py)
    foreach(view slice 3d)
      add_test(NAME gui.slice_drag_planes_${view}
               COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/slice_drag_planes.py
                       $<TARGET_FILE:hem> ${view})
      set_tests_properties(gui.slice_drag_planes_${view} PROPERTIES LABELS "gui" TIMEOUT 900
                           ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    endforeach()
    # the 3D view's navigation over MCP: look_from, projection, frame, grid, and the gizmo
    # and its column through the UI tree (their names, the flip, Orthographic)
    add_test(NAME gui.agent_view3d
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/agent_view3d.py
                     $<TARGET_FILE:hem>)
    set_tests_properties(gui.agent_view3d PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the same over MCP: app_control's layout focus and the button through the UI tree
    add_test(NAME gui.focus_toggle_mcp
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/focus_toggle_mcp.py
                     $<TARGET_FILE:hem>)
    set_tests_properties(gui.focus_toggle_mcp PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/focus-config-mcp")
    # thousands of point sources (a Rodin coil, 2638 sources): 3D, then the XY slice; no
    # frame's UI draw data overflows and no labels on the view overlap (hem --draw-check)
    add_test(NAME gui.smoke_many_sources
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/many_sources.py
                     $<TARGET_FILE:hem> ${CMAKE_BINARY_DIR})
    set_tests_properties(gui.smoke_many_sources PROPERTIES LABELS "gui" TIMEOUT 900
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the solver goes on while the system holds the frame loop (a menu of the menu bar open,
    # on macOS a real one): hem --modal-run-test (DESIGN.md, "Frames during system loops")
    add_test(NAME gui.modal_run
             COMMAND hem --smoke-test 40 --smoke-steps 6 --size 1600x900 --modal-run-test)
    set_tests_properties(gui.modal_run PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the run activity (no App Nap or idle sleep) is held while the run goes, released when it
    # is paused and held again when it goes on: hem --activity-test (DESIGN.md, "Runs in the
    # background")
    add_test(NAME gui.run_activity
             COMMAND hem --smoke-test 32 --smoke-steps 2 --size 1280x800 --activity-test)
    set_tests_properties(gui.run_activity PROPERTIES LABELS "gui" TIMEOUT 600
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the window resized as a drag on its edge does: frames drawn only by the resize
    # callbacks, each at the framebuffer's size, none inside another, the last one laid out
    # as a fresh launch at that size (screenshots smoke_resize_<W>x<H>.png)
    add_test(NAME gui.live_resize
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/live_resize.py
                     $<TARGET_FILE:hem> ${CMAKE_BINARY_DIR})
    set_tests_properties(gui.live_resize PROPERTIES LABELS "gui" TIMEOUT 900
                         ENVIRONMENT "HEM_CONFIG_DIR=${CMAKE_BINARY_DIR}/test-config")
    # the layout on the display at hand (1x under xvfb): framebuffer == window x scale, the
    # UI scale is the display's, every area and UI window (the welcome screen and the
    # Settings sheet too) inside the framebuffer; CI runs the same script on 2x and 1.5x
    # displays (docs/testing.md "HiDPI displays")
    add_test(NAME gui.hidpi_layout
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/hidpi_layout.py
                     $<TARGET_FILE:hem> ${CMAKE_BINARY_DIR}/hidpi-display)
    set_tests_properties(gui.hidpi_layout PROPERTIES LABELS "gui" TIMEOUT 900)
    # a .hem file opened from the file manager: `hem <path>` loads it, a damaged one is
    # refused; on Windows a second launch hands its path to the HEM that runs, on macOS the
    # open-documents event at launch and while running (CI runs it there as steps;
    # docs/hem-format.md "How the operating system recognises a .hem file")
    add_test(NAME gui.open_document
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/open_document.py
                     $<TARGET_FILE:hem> $<TARGET_FILE:hem-cli> ${CMAKE_BINARY_DIR}/open-document)
    set_tests_properties(gui.open_document PROPERTIES LABELS "gui" TIMEOUT 1800)

    # the view tabs show their whole names: one row at the default size (1x and 2x), two rows
    # of four in a narrow view, never a shortened name (DESIGN.md, "Results views")
    # nothing over the view but the content: no header or hint line at the view's top, the
    # corner label at the bottom left, in the slice and 3D at 75, 100 and 200 %
    add_test(NAME gui.view_clear
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/view_clear.py
                     $<TARGET_FILE:hem> ${CMAKE_BINARY_DIR}/view-clear)
    set_tests_properties(gui.view_clear PROPERTIES LABELS "gui" TIMEOUT 900)
    add_test(NAME gui.view_tabs
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/gui/view_tabs.py
                     $<TARGET_FILE:hem> ${CMAKE_BINARY_DIR}/view-tabs)
    set_tests_properties(gui.view_tabs PROPERTIES LABELS "gui" TIMEOUT 900)
  endif()
  add_test(NAME gui.tour_record
           COMMAND hem --tour ${CMAKE_SOURCE_DIR}/examples --record ${CMAKE_BINARY_DIR}/tour.mp4
                   --size 1600x900)
  set_tests_properties(gui.tour_record PROPERTIES LABELS "gui" TIMEOUT 2400)
endif()

# ---------------------------------------------------------------- fuzz targets
# the parsers of files and requests from outside (scenes, STL, WAV, checkpoints, MCP messages,
# numbers): with the fuzzing engine in the ClusterFuzzLite build, else replaying their seed
# corpus and regression inputs (label unit; docs/testing.md, "Fuzzing")
add_subdirectory(fuzz)

# ---------------------------------------------------------------- label check
# CI selects tests by label (ctest -L unit / gpu / gui, the bench job runs "bench" and the
# nightly workflow "nightly"): a test without one of those labels would be built but never
# run, so configuring fails instead.
get_property(_hem_tests DIRECTORY PROPERTY TESTS)
foreach(_t IN LISTS _hem_tests)
  get_test_property(${_t} LABELS _labels)
  if(NOT _labels OR NOT _labels MATCHES "(^|;)(unit|gpu|gui|bench|nightly)(;|$)")
    message(FATAL_ERROR "test '${_t}' has no 'unit', 'gpu', 'gui', 'bench' or 'nightly' label: "
                        "CI would never run it")
  endif()
  # tests run with the built-in workgroup shapes, so none of them spends seconds tuning a GPU
  # first (gpu.tune and gpu.vs_cpu check the tuning and the other shapes; benchmarks tune)
  if(NOT _labels MATCHES "(^|;)bench(;|$)")
    set_property(TEST ${_t} APPEND PROPERTY ENVIRONMENT HEM_GPU_TUNE=0)
  endif()
endforeach()
