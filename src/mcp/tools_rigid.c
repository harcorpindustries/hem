/*
 * Rigid-body results of an open world: each rigid module's bodies, joints, contacts and energy
 * budget (rigid_report), and a body's recorded motion a page at a time (rigid_series). Set-up
 * goes through the scene like every module: item_add / prop_set on physics[] with the
 * module.rigid, rigid.body and rigid.joint options.
 */
#include "mcp/internal.h"

#include "rigid/rigid.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORLD_P  "'world':{'type':'integer','description':'World id (default: the most recent)'}"
#define MODULE_P "'module':{'type':'string','description':'Rigid-body module (default: the first)'}"
#define PAGE_P                                                                                     \
    "'cursor':{'type':'string','description':'next_cursor of the last page'},'limit':{'type':"     \
    "'integer','minimum':1,'description':'Samples per page (default and most: the server page "    \
    "size)'}"

static const char *const k_motion[] = {"dynamic", "fixed", "kinematic"};

static void add_vec(cJSON *o, const char *key, const double *v, int n) {
    cJSON_AddItemToObject(o, key, cJSON_CreateDoubleArray(v, n));
}

/* The rigid module named by args.module (the first when absent). */
static void *rigid_of(HemWorld *w, const cJSON *args, const char **name, McpResult *r) {
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        void *st = rb_world_module(w, m, name);
        if (st && (!want || strcmp(want, *name) == 0)) {
            return st;
        }
    }
    if (want) {
        mcp_fail(r, "no rigid-body module '%s' in this world", want);
    } else {
        mcp_fail(r, "this world has no rigid-body module (add a physics entry of kind rigid)");
    }
    return NULL;
}

static void report_module(cJSON *o, void *st, const char *name) {
    const RbWorld *rw = rb_module_world(st);
    const RbSetup *su = rb_module_setup(st);
    RbReport rep;
    rb_module_report(st, &rep);
    cJSON_AddStringToObject(o, "name", name);
    cJSON_AddNumberToObject(o, "time", rep.time);
    cJSON_AddNumberToObject(o, "time_step", rep.dt);
    cJSON_AddNumberToObject(o, "steps", (double)rep.steps);
    cJSON_AddNumberToObject(o, "contacts", rep.ncontact);
    cJSON_AddNumberToObject(o, "joint_error", rep.joint_error);
    cJSON *e = cJSON_AddObjectToObject(o, "energy");
    cJSON_AddNumberToObject(e, "kinetic", rep.kinetic);
    cJSON_AddNumberToObject(e, "potential", rep.potential);
    cJSON_AddNumberToObject(e, "stored", rep.stored);
    cJSON_AddNumberToObject(e, "stored_at_start", rep.stored0);
    cJSON_AddNumberToObject(e, "work_in", rep.work_in);
    cJSON_AddNumberToObject(e, "lost_to_contacts", rep.lost_contacts);
    cJSON_AddNumberToObject(e, "lost_to_damping", rep.lost_damping);
    cJSON_AddNumberToObject(e, "joint_work", rep.joint_work);
    cJSON_AddNumberToObject(e, "residual", rep.residual);
    add_vec(o, "momentum", rep.momentum, 3);
    add_vec(o, "angular_momentum", rep.angular_momentum, 3);
    cJSON *bodies = cJSON_AddArrayToObject(o, "bodies");
    for (int i = 0; rw && su && i < rw->nbody; ++i) {
        const RbBody *b = &rw->body[i];
        cJSON *bo = cJSON_CreateObject();
        double q[4], w[3];
        rb_object_quat(b, q);
        rb_omega(b, w);
        size_t cnt = 0;
        rb_module_series(st, i, &cnt);
        cJSON_AddStringToObject(bo, "entity", su->obj[b->obj].name);
        cJSON_AddStringToObject(bo, "motion", k_motion[b->motion]);
        cJSON_AddNumberToObject(bo, "mass", b->m);
        add_vec(bo, "principal_moments", b->I, 3);
        add_vec(bo, "position", b->x, 3);
        add_vec(bo, "orientation", q, 4);
        add_vec(bo, "velocity", b->v, 3);
        add_vec(bo, "angular_velocity", w, 3);
        cJSON_AddNumberToObject(bo, "kinetic_energy", rb_kinetic(b));
        cJSON_AddNumberToObject(bo, "potential_energy", b->u);
        add_vec(bo, "force", b->F, 3);
        add_vec(bo, "torque", b->T, 3);
        cJSON_AddNumberToObject(bo, "samples", (double)cnt);
        cJSON_AddItemToArray(bodies, bo);
    }
    cJSON *joints = cJSON_AddArrayToObject(o, "joints");
    for (int j = 0; rw && su && j < rw->njoint; ++j) {
        const RbJoint *J = &rw->joint[j];
        cJSON *jo = cJSON_CreateObject();
        cJSON_AddStringToObject(jo, "name", rw->cfg->joint[j].name);
        cJSON_AddStringToObject(jo, "kind", J->kind == RB_JOINT_HINGE ? "hinge" : "ball");
        cJSON_AddStringToObject(jo, "body", su->obj[rw->body[J->a].obj].name);
        cJSON_AddStringToObject(jo, "other", J->b >= 0 ? su->obj[rw->body[J->b].obj].name : "");
        cJSON_AddItemToArray(joints, jo);
    }
}

static int t_rigid_report(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    int rc = -1;
    cJSON_AddNumberToObject(r->data, "world", mcp_world_id(h));
    cJSON_AddNumberToObject(r->data, "time", hem_world_time(w));
    cJSON *arr = cJSON_AddArrayToObject(r->data, "modules");
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = rb_world_module(w, m, &name);
        if (!st || (want && strcmp(want, name) != 0) || !rb_module_world(st)) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        report_module(o, st, name);
        cJSON_AddItemToArray(arr, o);
        rc = 0;
    }
    if (rc != 0 && want) {
        mcp_fail(r, "no rigid-body module '%s' in this world", want);
    } else if (rc != 0) {
        mcp_fail(r, "this world has no rigid-body module (add a physics entry of kind rigid)");
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

static int t_rigid_series(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = rigid_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const char *body = mcp_arg_str(args, "body");
    int bi = -1;
    if (rc == 0) {
        const RbWorld *rw = rb_module_world(st);
        bi = body ? rb_module_body_find(st, body) : (rw && rw->nbody > 0 ? 0 : -1);
        if (bi < 0) {
            rc = body ? mcp_fail(r, "no body '%s' in module '%s'", body, name)
                      : mcp_fail(r, "module '%s' has no bodies", name);
        }
    }
    double every = 1.0, limit = (double)c->srv->limits.page_size;
    long long cursor = 0;
    if (rc == 0 &&
        (mcp_arg_num(args, "every", &every, r) < 0 || mcp_arg_num(args, "limit", &limit, r) < 0 ||
         mcp_cursor(args, "cursor", &cursor, r) != 0)) {
        rc = -1;
    }
    if (rc == 0) {
        size_t n = 0;
        const double *x = rb_module_series(st, bi, &n);
        const long long stride = every < 1.0 ? 1 : (long long)every;
        const long long total = ((long long)n + stride - 1) / stride;
        const double page = (double)c->srv->limits.page_size;
        limit = limit < 1.0 ? 1.0 : (limit > page ? page : limit);
        const long long from = cursor < total ? cursor : total;
        long long to = from + (long long)limit;
        to = to < total ? to : total;
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(r->data, "body",
                                rb_module_setup(st)->obj[rb_module_world(st)->body[bi].obj].name);
        cJSON_AddStringToObject(r->data, "columns",
                                "time s, position m (3), orientation quaternion w x y z (4), "
                                "velocity m/s (3), angular velocity rad/s (3), kinetic energy J, "
                                "potential energy J");
        cJSON_AddNumberToObject(r->data, "every", (double)stride);
        cJSON *vals = cJSON_AddArrayToObject(r->data, "samples");
        for (long long i = from; i < to; ++i) {
            const size_t k = (size_t)(i * stride);
            cJSON_AddItemToArray(vals,
                                 cJSON_CreateDoubleArray(x + (size_t)RB_SAMPLE * k, RB_SAMPLE));
        }
        cJSON_AddNumberToObject(r->data, "offset", (double)from);
        cJSON_AddNumberToObject(r->data, "total", (double)total);
        mcp_next_cursor(r->data, "next_cursor", to, total);
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

const McpTool mcp_tools_rigid[] = {
    {"rigid_report", "Rigid-body report",
     "For each rigid-body module of an open world (or the one named): time, time step, steps, "
     "contacts now, the largest joint error, the energy budget (kinetic, potential, stored now "
     "and at the start, work of coupled forces, losses to contacts and damping, the scheme's "
     "residual), total momentum and angular momentum, each body (entity, motion, mass, "
     "principal moments, position, orientation quaternion, velocity, angular velocity, "
     "energies, the coupled force and torque, samples recorded) and each joint. Bodies and "
     "joints are set up in the scene: physics[] of kind rigid (world_schema ids module.rigid, "
     "rigid.body, rigid.joint).",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_rigid_report},
    {"rigid_series", "Rigid-body series",
     "A body's recorded motion a page at a time (follow next_cursor): per sample the time, "
     "centre of mass, orientation (quaternion w x y z of the object's axes), velocity, angular "
     "velocity, kinetic and potential energy. every: keep every n-th sample.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'body':{'type':'string',"
     "'description':'Object of the body (default: the first body)'},'every':{'type':'integer',"
     "'minimum':1}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_rigid_series},
};

const int mcp_tools_rigid_count = (int)(sizeof mcp_tools_rigid / sizeof mcp_tools_rigid[0]);
