/*
 * MCP particle tools (src/mcp/tools_lagrangian.c), end to end in memory: lagrangian_setup on a
 * scene's region, options edited by their paths (and refused out of range), a world opened and
 * run, lagrangian_report (counts, species, budgets), lagrangian_particles (paged, by species),
 * lagrangian_frames (the list and one frame), refusals; droplets two-way coupled to a fluid
 * (density_from, force_to, the drag in the reports); a sand block of material points (mpm):
 * its options by path, the report's mpm fields (step limit, plastic strain, stress), the
 * particles' and frames' extra columns; an SPH tank set up by lagrangian_setup (lattice
 * sources, sph options) and its report's sph object; grains (dem): their options, the report's
 * grains block and energy budget, the particles' and frames' grain columns.
 *
 * usage: test_mcp_lagrangian OUT_DIR
 */
#include "hem_test.h"

#include "mcp/mcp.h"
#include "particles/particles.h"
#include "platform/thread.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    }
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

static cJSON *wait_response(Cap *c, int id) {
    const double end = hem_clock_seconds() + 600.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_Duplicate(m, 1);
                cJSON_Delete(cJSON_DetachItemViaPointer(c->msgs, m));
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    return found;
}

static int g_id = 1;

/* tools/call with an argument object (consumed); structuredContent of the response, which the
 * caller deletes through *resp. */
static const cJSON *call(McpServer *srv, Cap *c, const char *tool, cJSON *args, int expect_ok,
                         cJSON **resp) {
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "name", tool);
    cJSON_AddItemToObject(params, "arguments", args ? args : cJSON_CreateObject());
    cJSON *msg = cJSON_CreateObject();
    const int id = ++g_id;
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", "tools/call");
    cJSON_AddItemToObject(msg, "params", params);
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    cJSON *r = wait_response(c, id);
    *resp = r;
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    CHECK(res != NULL);
    if (err == expect_ok) {
        char *s = cJSON_PrintUnformatted(r);
        fprintf(stderr, "tool %s %s: %.800s\n", tool, expect_ok ? "failed" : "did not fail",
                s ? s : "");
        free(s);
    }
    CHECK(err != expect_ok);
    return cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
}

static void call0(McpServer *srv, Cap *c, const char *tool, const char *args_json, int expect_ok) {
    cJSON *resp = NULL;
    call(srv, c, tool, cJSON_Parse(args_json), expect_ok, &resp);
    cJSON_Delete(resp);
}

static double num(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

static const char k_scene[] =
    "{\"schema_version\":2,\"name\":\"dust\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},"
    "\"regions\":[{\"name\":\"room\",\"min\":[0,0,0],\"max\":[4,4,4],\"cell\":0.5}],"
    "\"world\":{\"window\":0.05,\"end_time\":0.5}}";

static void test_tools(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "dust");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_scene));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    /* a module in one step: grains under gravity, a fed stream of tracers */
    call0(srv, c, "lagrangian_setup",
          "{\"scene\":\"dust\",\"region\":\"room\",\"name\":\"dust\",\"options\":{"
          "\"gravity\":\"standard\",\"time_step\":0.005,\"device\":\"cpu\","
          "\"species\":[{\"name\":\"grain\",\"method\":\"ballistic\",\"density\":2500,"
          "\"diameter\":0.001},{\"name\":\"smoke\"}],"
          "\"sources\":[{\"species\":\"grain\",\"min\":[1,1,2],\"max\":[3,3,3],\"count\":400},"
          "{\"species\":\"smoke\",\"min\":[0,2,2],\"max\":[0,2,2],\"rate\":1000,"
          "\"velocity\":[2,0,0]}],"
          "\"boundaries\":[{\"where\":\"zmin\",\"type\":\"reflect\"}]}}",
          1);
    /* options by their paths, checked against the schema */
    call0(srv, c, "prop_set",
          "{\"scene\":\"dust\",\"path\":\"physics/dust/species/0/density\",\"value\":2600}", 1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"dust\",\"path\":\"physics/dust/species/0/method\",\"value\":\"rocket\"}",
          0);
    call0(srv, c, "prop_set",
          "{\"scene\":\"dust\",\"path\":\"physics/dust/time_step\",\"value\":-1}", 0);
    const cJSON *d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"dust\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[512];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "lagrangian_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *sp = cJSON_GetObjectItemCaseSensitive(m0, "species");
    const double held = num(m0, "held"), inj = num(m0, "injected"), rem = num(m0, "removed");
    printf("  lagrangian_report: %g steps, held %g, injected %g, removed %g, %g frames\n",
           num(m0, "steps"), held, inj, rem, num(m0, "frames"));
    CHECK(num(m0, "steps") == 100.0);
    CHECK(inj == held + rem + num(m0, "dropped"));
    CHECK(inj == 400.0 + 500.0);
    CHECK(num(cJSON_GetArrayItem(sp, 0), "held") == 400.0);
    CHECK(num(m0, "frames") == 11.0);
    CHECK(fabs(num(cJSON_GetArrayItem(sp, 0), "particle_mass") -
               2600.0 * 3.14159265358979323846 * 1e-9 / 6.0) < 1e-15);
    cJSON_Delete(resp);
    /* the particles a page at a time, one species */
    snprintf(args, sizeof args, "{\"world\":%d,\"species\":\"grain\",\"limit\":50}", world);
    d = call(srv, c, "lagrangian_particles", cJSON_Parse(args), 1, &resp);
    const cJSON *ps = cJSON_GetObjectItemCaseSensitive(d, "particles");
    CHECK(cJSON_GetArraySize(ps) == 50 && num(d, "total") == 400.0);
    const cJSON *p0 = cJSON_GetArrayItem(ps, 0);
    CHECK(cJSON_GetArraySize(p0) == 8 && cJSON_GetArrayItem(p0, 1)->valuedouble == 0.0);
    /* the grains fell freely for 0.5 s: their vertical speed is g t (none reached the floor) */
    CHECK(fabs(cJSON_GetArrayItem(p0, 7)->valuedouble + 9.80665 * 0.5) < 1e-3);
    const cJSON *next = cJSON_GetObjectItemCaseSensitive(d, "next_cursor");
    CHECK(cJSON_IsString(next));
    cJSON_Delete(resp);
    /* frames: the list, then one frame's sample */
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    d = call(srv, c, "lagrangian_frames", cJSON_Parse(args), 1, &resp);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(d, "list");
    CHECK(cJSON_GetArraySize(list) == 11);
    CHECK(fabs(num(cJSON_GetArrayItem(list, 10), "time") - 0.5) < 1e-12);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"frame\":0,\"limit\":5}", world);
    d = call(srv, c, "lagrangian_frames", cJSON_Parse(args), 1, &resp);
    CHECK(num(d, "held") == 400.0 && num(d, "total") == 400.0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "particles")) == 5);
    cJSON_Delete(resp);
    /* refusals */
    snprintf(args, sizeof args, "{\"world\":%d,\"frame\":99}", world);
    call0(srv, c, "lagrangian_frames", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"species\":\"nothing\"}", world);
    call0(srv, c, "lagrangian_particles", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"nothing\"}", world);
    call0(srv, c, "lagrangian_report", args, 0);
    call0(srv, c, "lagrangian_setup", "{\"scene\":\"dust\"}", 0);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
    call0(srv, c, "lagrangian_report", args, 0); /* closed */
}

/* Droplets through MCP: a fluid in a periodic box, droplets thrown through it with the flow's
 * velocity and density coupled in and their drag sent back (density_from, force_to), the
 * report's drag information and the fluid's coupled force. */
static const char k_spray[] =
    "{\"schema_version\":2,\"name\":\"spray\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},"
    "\"materials\":[{\"name\":\"goo\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
    "\"viscosity\":250}}],"
    "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.4,0.4,0.4],\"cell\":0.05}],"
    "\"physics\":[{\"name\":\"flow\",\"kind\":\"fluid\",\"region\":\"box\",\"background\":\"goo\","
    "\"device\":\"cpu\",\"time_step\":0.001,\"velocity_scale\":1,"
    "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}],"
    "\"world\":{\"window\":0.01,\"end_time\":0.05}}";

static void test_droplets(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "spray");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_spray));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    call0(srv, c, "lagrangian_setup",
          "{\"scene\":\"spray\",\"region\":\"box\",\"name\":\"drops\","
          "\"carrier_from\":\"flow.u\",\"density_from\":\"flow.rho\","
          "\"force_to\":\"flow.force_density\",\"options\":{\"device\":\"cpu\","
          "\"gravity\":\"none\",\"time_step\":0.001,\"carrier_viscosity\":250,"
          "\"species\":[{\"name\":\"d\",\"method\":\"droplet\",\"drag\":\"stokes\","
          "\"density\":10000,\"diameter\":0.004,\"weight\":100}],"
          "\"sources\":[{\"species\":\"d\",\"min\":[0,0,0],\"max\":[0.4,0.4,0.2],"
          "\"count\":300,\"velocity\":[1,0,0]}],"
          "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}}",
          1);
    /* the drag law and the carrier by their paths, checked against the schema */
    call0(srv, c, "prop_set",
          "{\"scene\":\"spray\",\"path\":\"physics/drops/species/0/drag\",\"value\":"
          "\"schiller_naumann\"}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"spray\",\"path\":\"physics/drops/species/0/drag\",\"value\":\"newton\"}",
          0);
    call0(srv, c, "prop_set",
          "{\"scene\":\"spray\",\"path\":\"physics/drops/carrier_viscosity\",\"value\":0}", 0);
    const cJSON *d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"spray\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[256];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "lagrangian_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *sp = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(m0, "species"), 0);
    const cJSON *cr = cJSON_GetObjectItemCaseSensitive(m0, "carrier");
    const cJSON *imp = cJSON_GetObjectItemCaseSensitive(cr, "drag_impulse");
    const double tau = num(sp, "relaxation_time");
    const double ix = cJSON_IsArray(imp) ? cJSON_GetArrayItem(imp, 0)->valuedouble : NAN;
    const char *drag = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(sp, "drag"));
    const char *meth = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(sp, "method"));
    printf("  lagrangian_report (droplets): drag %s, relaxation time %.4e s, carrier density "
           "%g, impulse to the carrier %.6f N s\n",
           drag ? drag : "?", tau, num(cr, "density"), ix);
    CHECK(meth && strcmp(meth, "droplet") == 0);
    CHECK(drag && strcmp(drag, "schiller_naumann") == 0);
    CHECK(fabs(tau - 10000.0 * 0.004 * 0.004 / (18.0 * 250.0)) < 1e-12);
    CHECK(cr != NULL && num(cr, "viscosity") == 250.0 && ix > 0.0);
    const char *ex = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cr, "exchange"));
    CHECK(ex && strcmp(ex, "two_way_implicit") == 0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(cr, "drag_force")) == 3);
    cJSON_Delete(resp);
    d = call(srv, c, "fluid_report", cJSON_Parse(args), 1, &resp);
    const cJSON *f0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *mom = cJSON_GetObjectItemCaseSensitive(f0, "momentum_kg_m_s");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(f0, "coupled_force_n")) == 3);
    CHECK(cJSON_IsArray(mom) && cJSON_GetArrayItem(mom, 0)->valuedouble > 0.0);
    cJSON_Delete(resp);
    call0(srv, c, "world_close", args, 1);
}

static void test_mpm(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "sand");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_scene));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    call0(srv, c, "lagrangian_setup",
          "{\"scene\":\"sand\",\"region\":\"room\",\"name\":\"sand\",\"options\":{"
          "\"gravity\":\"standard\",\"device\":\"cpu\","
          "\"species\":[{\"name\":\"sand\",\"method\":\"mpm\",\"model\":\"sand\","
          "\"density\":1600,\"youngs_modulus\":1e5}],"
          "\"sources\":[{\"species\":\"sand\",\"fill\":\"lattice\",\"spacing\":0.25,"
          "\"min\":[1.5,1.5,0.75],\"max\":[2.5,2.5,2.75]}],"
          "\"boundaries\":[{\"where\":\"all\",\"mpm_wall\":\"separate\"}]}}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"sand\",\"path\":\"physics/sand/species/0/friction_angle\","
          "\"value\":35}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"sand\",\"path\":\"physics/sand/boundaries/0/friction\",\"value\":0.4}", 1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"sand\",\"path\":\"physics/sand/species/0/poisson_ratio\",\"value\":0.6}",
          0);
    call0(srv, c, "prop_set",
          "{\"scene\":\"sand\",\"path\":\"physics/sand/boundaries/0/mpm_wall\",\"value\":\"glue\"}",
          0);
    const cJSON *d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"sand\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[256];
    snprintf(args, sizeof args, "{\"world\":%d,\"until\":0.2}", world);
    call0(srv, c, "world_run", args, 1);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    d = call(srv, c, "lagrangian_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *mp = cJSON_GetObjectItemCaseSensitive(m0, "mpm");
    const cJSON *s0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(m0, "species"), 0);
    const double c_wave = sqrt((1e5 * 0.7 / (1.3 * 0.4) / 1.0) / 1600.0);
    printf("  mpm report: %g points, step %.4g s (limit %.4g s, wave %.4g m/s), plastic strain "
           "up to %.4g, stress up to %.4g Pa, J %.4g to %.4g\n",
           num(mp, "held"), num(m0, "time_step"), num(mp, "time_step_limit"), num(mp, "wave_speed"),
           num(mp, "plastic_strain_max"), num(mp, "stress_max"), num(mp, "J_min"),
           num(mp, "J_max"));
    CHECK(num(mp, "held") == 4.0 * 4.0 * 8.0);
    CHECK(fabs(num(mp, "wave_speed") - c_wave) < 1e-9 * c_wave);
    CHECK(fabs(num(mp, "time_step_limit") - 0.3 * 0.5 / c_wave) < 1e-9);
    CHECK(num(m0, "time_step") == fmin(0.001, num(mp, "time_step_limit")));
    CHECK(num(mp, "stress_max") > 0.0 && num(mp, "J_min") > 0.0);
    CHECK(num(mp, "plastic_strain_max") >= 0.0);
    const cJSON *model = cJSON_GetObjectItemCaseSensitive(s0, "model");
    CHECK(cJSON_IsString(model) && strcmp(model->valuestring, "sand") == 0);
    CHECK(fabs(num(m0, "mass") - 1600.0 * 2.0) < 1e-3);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"limit\":3}", world);
    d = call(srv, c, "lagrangian_particles", cJSON_Parse(args), 1, &resp);
    const cJSON *p0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "particles"), 0);
    CHECK(cJSON_GetArraySize(p0) == 12 && cJSON_GetArrayItem(p0, 11)->valuedouble > 0.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"frame\":0,\"limit\":2}", world);
    d = call(srv, c, "lagrangian_frames", cJSON_Parse(args), 1, &resp);
    p0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "particles"), 0);
    CHECK(cJSON_GetArraySize(p0) == 1 + PT_FRAME_CHANNELS);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
}

static const char k_tank[] =
    "{\"schema_version\":2,\"name\":\"tank\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},"
    "\"regions\":[{\"name\":\"tank\",\"min\":[-0.02,0,-0.02],\"max\":[0.12,0.02,0.14],"
    "\"cell\":0.02}],\"world\":{\"window\":0.01,\"end_time\":0.05}}";

static void test_sph_tools(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "tank");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_tank));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    call0(srv, c, "lagrangian_setup",
          "{\"scene\":\"tank\",\"region\":\"tank\",\"name\":\"water\",\"options\":{"
          "\"gravity\":\"standard\",\"device\":\"cpu\",\"sph_dimensions\":2,"
          "\"sph_spacing\":0.005,\"species\":[{\"name\":\"w\",\"method\":\"sph\"},"
          "{\"name\":\"b\",\"method\":\"sph_boundary\"}],"
          "\"sources\":[{\"species\":\"w\",\"fill\":\"lattice\",\"min\":[0,0.01,0],"
          "\"max\":[0.1,0.01,0.1]},{\"species\":\"b\",\"fill\":\"lattice\","
          "\"min\":[-0.015,0.01,-0.015],\"max\":[0.115,0.01,0]}],"
          "\"boundaries\":[{\"where\":\"all\",\"type\":\"reflect\"}]}}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"tank\",\"path\":\"physics/water/sph_dimensions\",\"value\":4}", 0);
    call0(srv, c, "prop_set",
          "{\"scene\":\"tank\",\"path\":\"physics/water/sph_viscosity\",\"value\":0.05}", 1);
    const cJSON *d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"tank\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[256];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "lagrangian_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *h = cJSON_GetObjectItemCaseSensitive(m0, "sph");
    printf("  SPH tank by MCP: held %g, mass %g kg, sound speed %g m/s, %g sub-steps of %g s, "
           "Mach %g, density error %g\n",
           num(m0, "held"), num(m0, "mass"), num(h, "sound_speed"), num(h, "sub_steps"),
           num(h, "sub_step"), num(h, "mach"), num(h, "density_error"));
    /* 20 x 20 liquid, 26 x 3 floor; 1000 kg/m^3 x 5 mm x 5 mm x 2 cm each */
    CHECK(num(m0, "held") == 400.0 + 78.0);
    CHECK(fabs(num(m0, "mass") - 478.0 * 1000.0 * 0.005 * 0.005 * 0.02) < 1e-9);
    CHECK(cJSON_IsObject(h) && num(h, "sub_steps") >= 2.0 && num(h, "sound_speed") > 19.0 &&
          num(h, "sound_speed") < 20.5 && num(h, "mach") < 0.1);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"species\":\"w\",\"limit\":3}", world);
    d = call(srv, c, "lagrangian_particles", cJSON_Parse(args), 1, &resp);
    const cJSON *p0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "particles"), 0);
    CHECK(cJSON_GetArraySize(p0) == 10 && cJSON_GetArrayItem(p0, 8)->valuedouble > 990.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
}

static const char k_box[] =
    "{\"schema_version\":2,\"name\":\"bench\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},"
    "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.02,0.02,0.02],\"cell\":0.0025}],"
    "\"world\":{\"window\":0.01,\"end_time\":0.1}}";

static void test_grains(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "bench");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_box));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    call0(srv, c, "lagrangian_setup",
          "{\"scene\":\"bench\",\"region\":\"box\",\"name\":\"sand\",\"options\":{"
          "\"device\":\"cpu\",\"gravity\":\"standard\",\"time_step\":0.004,"
          "\"ground\":\"disc\",\"ground_height\":0.002,\"ground_center\":[0.01,0.01,0],"
          "\"ground_radius\":0.008,\"wall_friction\":0.8,\"wall_rolling_friction\":0.3,"
          "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"none\","
          "\"density\":2650,\"diameter\":0.002,\"youngs_modulus\":1e6}],"
          "\"sources\":[{\"species\":\"g\",\"min\":[0.01,0.01,0.016],"
          "\"max\":[0.01,0.01,0.016],\"rate\":250,\"size_spread\":0.1,"
          "\"velocity\":[0,0,-0.7],\"velocity_spread\":[0.05,0.05,0]}]}}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"bench\",\"path\":\"physics/sand/species/0/rolling_friction\","
          "\"value\":0.1}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"bench\",\"path\":\"physics/sand/species/0/restitution\",\"value\":2}", 0);
    const cJSON *d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"bench\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[256];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "lagrangian_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *gr = cJSON_GetObjectItemCaseSensitive(m0, "grains");
    const cJSON *en = cJSON_GetObjectItemCaseSensitive(m0, "energy");
    const cJSON *sp = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(m0, "species"), 0);
    printf("  lagrangian_report (grains): %g sub-steps of %.3g s, %g contacts, coordination "
           "%.3f, lost %.4g J to damping and %.4g J to friction, residual %.3g J\n",
           num(gr, "substeps"), num(gr, "sub_step"), num(gr, "contacts"),
           num(gr, "coordination_number"), num(en, "loss_damping"), num(en, "loss_friction"),
           num(en, "budget_residual"));
    CHECK(gr && num(gr, "substeps") >= 1.0 && num(gr, "contacts") > 0.0);
    CHECK(num(gr, "coordination_number") > 0.0 && num(gr, "rayleigh_time") > 0.0);
    CHECK(en && num(en, "loss_damping") > 0.0 && isfinite(num(en, "budget_residual")));
    CHECK(num(sp, "rolling_friction") == 0.1 && num(sp, "damping_ratio") > 0.0);
    cJSON_Delete(resp);
    d = call(srv, c, "lagrangian_particles", cJSON_Parse(args), 1, &resp);
    const cJSON *row = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "particles"), 0);
    CHECK(cJSON_GetArraySize(row) == 13 && cJSON_GetArrayItem(row, 8)->valuedouble > 0.0009);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"frame\":1}", world);
    d = call(srv, c, "lagrangian_frames", cJSON_Parse(args), 1, &resp);
    row = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "particles"), 0);
    CHECK(cJSON_GetArraySize(row) == 1 + PT_FRAME_CHANNELS);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_lagrangian OUT_DIR\n");
        return 2;
    }
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argv[1];
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (srv) {
        const int before = hem_test_failures;
        test_tools(srv, &c);
        printf("[%s] test_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        const int before2 = hem_test_failures;
        test_droplets(srv, &c);
        printf("[%s] test_droplets\n", hem_test_failures == before2 ? " OK " : "FAIL");
        const int before3 = hem_test_failures;
        test_mpm(srv, &c);
        printf("[%s] test_mpm\n", hem_test_failures == before3 ? " OK " : "FAIL");
        const int before_sph = hem_test_failures;
        test_sph_tools(srv, &c);
        printf("[%s] test_sph_tools\n", hem_test_failures == before_sph ? " OK " : "FAIL");
        const int before_dem = hem_test_failures;
        test_grains(srv, &c);
        printf("[%s] test_grains\n", hem_test_failures == before_dem ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
