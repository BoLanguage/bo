#include "bo.h"
#include <assert.h>
#include <time.h>

static Val wu(const char *name) { return list_of1(from_op(as_list(str_list(name)))); }

static void run(Machine *m, const char *code) {
    assert(execute(m, code, strlen(code), "test", 1));
}

static void check_equal(Machine *m, Val a, Val b, int equal) {
    for (int i = 0; i < 120; i++) {
        m->data->items[0] = a;
        m->data->items[1] = b;
        m->data->len = 2;
        run(m, "OP-EQ");
        assert(m->data->len == 3 && as_num(m->data->items[2]) == equal);
        m->data->len = 2;
        run(m, "OP-NE");
        assert(m->data->len == 3 && as_num(m->data->items[2]) == !equal);
    }
}

static Stack *direct_op_stack(Machine *m, const char *name) {
    Val key = list_of1(from_op(as_list(str_list(name))));
    for (size_t i = 0; i < m->tcap; i++) {
        for (Stack *s = m->table[i]; s; s = s->chain) {
            if (val_equal(s->key, key)) return s;
        }
    }
    return NULL;
}

static Code *direct_op_code(Machine *m, const char *name) {
    Stack *s = direct_op_stack(m, name);
    return s && s->len && is_list(s->items[s->len - 1])
        ? as_list(s->items[s->len - 1])->code : NULL;
}

static void check_units(Val op) {
    Val items[] = {from_num(42), list_of2(from_num(1), from_num(2)), op};
    Val empty = list_from(NULL, 0), rest, unit, combined, element;
    int type;
    for (int i = 0; i < 3; i++) {
        unit = list_of1(items[i]);
        assert(unit_type(unit, &type) == UNIT_OK && type == i);
        for (int right = 0; right < 2; right++) {
            Val original[] = {items[i], from_num(3), from_num(4)};
            if (right) {
                original[0] = from_num(3);
                original[1] = from_num(4);
                original[2] = items[i];
            }
            Val list = list_from(original, 3);
            assert(unit_uncons(list, right, &rest, &unit) == UNIT_OK);
            assert(unit_element(unit, &element) == UNIT_OK && val_equal(element, items[i]));
            assert(unit_cons(rest, unit, right, &combined) == UNIT_OK);
            assert(val_equal(combined, list));
        }
    }
    assert(unit_element(empty, &element) == UNIT_TYPE_ERROR);
    assert(unit_type(list_of2(from_num(1), from_num(2)), &type) == UNIT_TYPE_ERROR);
    assert(unit_cons(empty, empty, 0, &combined) == UNIT_TYPE_ERROR);
    assert(unit_cons(from_num(1), list_of1(from_num(2)), 0, &combined) == UNIT_TYPE_ERROR);
    assert(unit_uncons(empty, 0, &rest, &unit) == UNIT_STACK_ERROR);
    assert(unit_uncons(from_num(1), 0, &rest, &unit) == UNIT_TYPE_ERROR);
}

static void check_op_conversions(void) {
    const char *names[] = {"OP", "op", "+", "@", "$", "DOTTED.NAME",
                           "π", "😀", "١٢٣", "１２３", "1١", "١.2", "1e٢"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        Val text = str_list(names[i]), unit, result;
        assert(name_to_selector(text, &unit) == NAME_OK);
        assert(as_list(unit)->len == 1 && is_op(as_list(unit)->items[0]));
        assert(selector_to_name(unit, &result) == NAME_OK && val_equal(text, result));
        Val another;
        assert(name_to_selector(result, &another) == NAME_OK && val_equal(unit, another));
    }
    const char *invalid[] = {"", "a b", "a\nb", "(OP)", "\"OP\"", "123",
                             "1.5", "1e999", "\xc2\xa0", "\xe2\x80\xa8"};
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        Val unit;
        assert(name_to_selector(str_list(invalid[i]), &unit) == NAME_REPRESENTATION_ERROR);
    }
    Val unit, text;
    Val invalid_codepoints[] = {from_num(0), from_num(-1), from_num(0x110000), from_num(0xd800)};
    for (size_t i = 0; i < sizeof invalid_codepoints / sizeof invalid_codepoints[0]; i++)
        assert(name_to_selector(list_of1(invalid_codepoints[i]), &unit) == NAME_REPRESENTATION_ERROR);
    assert(name_to_selector(from_num(1), &unit) == NAME_TYPE_ERROR);
    assert(name_to_selector(list_of1(from_num(1.5)), &unit) == NAME_TYPE_ERROR);
    assert(name_to_selector(list_of1(list_of1(from_num(65))), &unit) == NAME_TYPE_ERROR);
    assert(selector_to_name(list_of1(from_num(1)), &text) == NAME_TYPE_ERROR);
    assert(selector_to_name(list_from(NULL, 0), &text) == NAME_TYPE_ERROR);
    assert(selector_to_name(list_of2(from_num(1), from_num(2)), &text) == NAME_TYPE_ERROR);
    assert(selector_to_name(list_of1(from_op(as_list(str_list("a b")))), &text)
           == NAME_REPRESENTATION_ERROR);
}

static void check_op_render(Machine *m) {
    m->data->items = realloc(m->data->items, sizeof(Val));
    assert(m->data->items);
    m->data->cap = 1;
    m->data->items[0] = from_op(as_list(str_list("@")));
    m->data->len = 1;
    FILE *output = tmpfile();
    assert(output);
    dump_stack(m, output);
    rewind(output);
    char rendered[8];
    assert(fgets(rendered, sizeof rendered, output));
    assert(!strcmp(rendered, "@\n"));
    assert(!fclose(output));
    m->data->len = 0;
}

static void check_default_wrappers(Machine *m) {
    static const struct { const char *name, *primitive; } wrappers[] = {
        {"snapshot", "SNAPSHOT"}, {"depth", "DEPTH"}, {"clear", "CLEAR"},
        {"drop", "DROP"}, {"pick", "PICK"}, {"roll", "ROLL"},
        {"unit", "UNIT"},
        {"consl", "CONSL"}, {"consr", "CONSR"}, {"unconsl", "UNCONSL"},
        {"unconsr", "UNCONSR"}, {"type", "TYPE"}, {"ratio", "RATIO"},
        {"apply", "APPLY"}, {"ifte", "IFTE"}, {"+", "ADD"}, {"-", "SUB"},
        {"*", "MUL"}, {"/", "DIV"}, {"//", "IDIV"}, {"^", "POW"}, {"=", "EQUAL"},
        {".", "BROADCAST"}, {"..", "REDUCE"}, {"::", "RANGE"},
        {"open", "OPEN"}, {"close", "CLOSE"}, {"read", "READ"}, {"write", "WRITE"},
        {"catch", "CATCH"}, {"call", "CALL"}, {"throw", "THROW"}, {"rethrow", "RETHROW"},
        {"exit", "EXIT"}, {"abort", "ABORT"}, {"time", "TIME"},
        {"breakpoint", "BREAKPOINT"}, {"step", "STEP"}, {"next", "NEXT"}, {"continue", "CONTINUE"},
        {"stop", "STOP"}, {"backtrace", "BACKTRACE"},
        {"unittype", "UNITTYPE"}, {"selector", "SELECTOR"}, {"name", "NAME"},
        {"included", "INCLUDED"},
        {"array", "ARRAY"}, {"shape", "SHAPE"}, {"rank", "RANK"},
        {"reshape", "RESHAPE"}, {"->", "FETCH"}, {"<-", "STORE"},
        {"chunk", "CHUNK"}, {"concat", "CONCAT"}, {"dot", "DOT"},
        {"mean", "MEAN"}, {"median", "MEDIAN"}, {"transpose", "TRANSPOSE"},
        {"outer", "OUTER"}, {"matmul", "MATMUL"},
    };
    assert(!m->data->len);
    gc_collect(m);
    for (size_t i = 0; i < sizeof wrappers / sizeof wrappers[0]; i++) {
        Val op = from_op(as_list(str_list(wrappers[i].name)));
        Val primitive = from_op(as_list(str_list(wrappers[i].primitive)));
        Val key = list_of1(op);
        Val expected = list_of2(list_from(NULL, 0), primitive);
        Stack *found = NULL;
        for (size_t j = 0; j < m->tcap; j++)
            for (Stack *s = m->table[j]; s; s = s->chain)
                if (val_equal(s->key, key)) found = s;
        assert(found && !found->locked && found->len == 1);
        assert(val_equal(found->items[0], expected));
    }
    run(m, "1 2 + 9 0.5 ^");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 3 && as_num(m->data->items[1]) == 3);
    m->data->len = 0;
}

static void check_no_initial_wrappers(Machine *m) {
    static const char *names[] = {
        "snapshot", "depth", "clear", "lock", "unlock", "drop", "pick", "roll",
        "unit", "consl", "consr", "unconsl", "unconsr", "type", "ratio",
        "apply", "ifte", "+", "-", "*", "/", "//", "^", "=", ".", "..",
        "open", "close", "read", "write", "catch", "call",
        "throw", "rethrow", "exit", "abort", "breakpoint", "step", "next", "continue", "stop", "backtrace",
        "unittype", "selector", "name",
        "include", "included", "require", "array", "shape", "rank", "reshape", "->",
        "<-", ":", "::",
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        Val op = from_op(as_list(str_list(names[i])));
        Stack *found = NULL;
        Val key = list_of1(op);
        for (size_t j = 0; j < m->tcap; j++)
            for (Stack *s = m->table[j]; s; s = s->chain)
                if (val_equal(s->key, key)) found = s;
        assert(!found || !found->len);
    }
}

static void check_op_lowering(void) {
    const char *source = "\n(OP 1 2) \"OP\" OP name selector ١٢٣";
    Forms forms;
    LowerErr error;
    assert(!lower_op_forms(source, strlen(source), 1, 0, &forms, &error));
    assert(forms.n == 6);
    for (size_t i = 0; i < forms.n; i++) assert(forms.f[i].line == 2);
    Val op_unit, name_unit, selector_unit, unicode_unit;
    assert(name_to_selector(str_list("OP"), &op_unit) == NAME_OK);
    assert(name_to_selector(str_list("name"), &name_unit) == NAME_OK);
    assert(name_to_selector(str_list("selector"), &selector_unit) == NAME_OK);
    assert(name_to_selector(str_list("١٢٣"), &unicode_unit) == NAME_OK);
    Val elements[] = {as_list(op_unit)->items[0], from_num(1), from_num(2)};
    assert(val_equal(forms.f[0].list, list_of1(list_from(elements, 3))));
    assert(val_equal(forms.f[1].list, list_of1(str_list("OP"))));
    assert(val_equal(forms.f[2].list, op_unit));
    assert(val_equal(forms.f[3].list, name_unit));
    assert(val_equal(forms.f[4].list, selector_unit));
    assert(val_equal(forms.f[5].list, unicode_unit));
    free(forms.f);
    /* in a file (owner 3) a `__` op is private: unequal to the plain op, and `name` then `selector` cannot bring it back */
    const char *private_source = "__a __a a";
    assert(!lower_op_forms(private_source, strlen(private_source), 1, 3, &forms, &error));
    Val first = as_list(forms.f[0].list)->items[0], second = as_list(forms.f[1].list)->items[0];
    Val plain = as_list(forms.f[2].list)->items[0], back, text, again;
    assert(as_op(first)->owner == 3 && as_op(plain)->owner == 0);
    assert(val_equal(list_of1(first), list_of1(second)) && !val_equal(list_of1(first), list_of1(plain)));
    assert(val_hash(first) != val_hash(from_op(as_list(str_list("__a")))));
    assert(selector_to_name(list_of1(first), &text) == NAME_OK && name_to_selector(text, &again) == NAME_OK);
    back = as_list(again)->items[0];
    assert(as_op(back)->owner == 0 && !val_equal(back, first));
    free(forms.f);
    assert(!lower_op_forms(private_source, strlen(private_source), 1, 0, &forms, &error));
    assert(as_op(as_list(forms.f[0].list)->items[0])->owner == 0);
    free(forms.f);
    const char nul[] = {'\0'};
    assert(lower_op_forms(nul, sizeof nul, 1, 0, &forms, &error));
    free(forms.f);
    assert(lower_op_forms("1e999", 5, 1, 0, &forms, &error));
    free(forms.f);
}

static void run_ops(Machine *m, const char *source) {
    Forms forms;
    LowerErr error;
    assert(!lower_op_forms(source, strlen(source), 1, 0, &forms, &error));
    Val *items = malloc(forms.n * sizeof *items);
    assert(items || !forms.n);
    for (size_t i = 0; i < forms.n; i++) {
        List *form = as_list(forms.f[i].list);
        assert(form->len == 1);
        items[i] = form->items[0];
    }
    Val program = list_from(items, (uint32_t)forms.n);
    free(items);
    free(forms.f);
    machine_run(m, program);
}

static void assert_compiled_op(Machine *m, const char *name) {
    Code *code = direct_op_code(m, name);
    assert(code);
}

static void check_initial_specializations(Machine *m) {
    static const struct { const char *source, *name; int hot; double result; } cases[] = {
        {"(1 2 drop) (CHECK-DROP) PUSH CHECK-DROP", "CHECK-DROP", H_DROP, 1},
        {"(6 2 +) (CHECK-ADD) PUSH CHECK-ADD", "CHECK-ADD", H_ADD, 8},
        {"(6 2 -) (CHECK-SUB) PUSH CHECK-SUB", "CHECK-SUB", H_SUB, 4},
        {"(6 2 *) (CHECK-MUL) PUSH CHECK-MUL", "CHECK-MUL", H_MUL, 12},
        {"(7 2 /) (CHECK-DIV) PUSH CHECK-DIV", "CHECK-DIV", H_DIV, 3.5},
        {"(7 2 //) (CHECK-IDIV) PUSH CHECK-IDIV", "CHECK-IDIV", H_IDIV, 3},
        {"(6 6 =) (CHECK-EQU) PUSH CHECK-EQU", "CHECK-EQU", H_EQ, 1},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        run(m, cases[i].source);
        assert(m->data->len == 1 && as_num(m->data->items[0]) == cases[i].result);
        m->data->len = 0;
        Code *code = direct_op_code(m, cases[i].name);
        assert(code);
        int matches = 0;
        for (int j = 0; j < code->n; j++)
            matches += code->instrs[j].kind == I_SPECIALIZED && code->instrs[j].hot == cases[i].hot;
        assert(matches == !!m->optimize_instrs);
    }
}

static void check_literal_stack_specializations(Machine *m) {
    static const struct { const char *op; int hot; } cases[] = {
        {"pick", H_PICKK}, {"roll", H_ROLLK},
    };
    const int indexes[] = {0, 63, 64};
    if (m->data->cap < 65) {
        m->data->items = realloc(m->data->items, 65 * sizeof(Val));
        assert(m->data->items);
        m->data->cap = 65;
    }
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (size_t j = 0; j < sizeof indexes / sizeof indexes[0]; j++) {
            char source[128], name[64];
            assert(snprintf(name, sizeof name, "CHECK-%s-%d", cases[i].op, indexes[j])
                   < (int)sizeof name);
            assert(snprintf(source, sizeof source, "(%d %s) (%s) PUSH",
                            indexes[j], cases[i].op, name) < (int)sizeof source);
            m->data->len = 0;
            run(m, source);
            for (int k = 0; k < 65; k++) m->data->items[k] = from_num(k);
            m->data->len = 65;
            run(m, name);
            assert(m->data->len == (cases[i].hot == H_PICKK ? 66 : 65));
            assert(as_num(m->data->items[m->data->len - 1]) == 64 - indexes[j]);
            Code *code = direct_op_code(m, name);
            assert(code);
            int matches = 0;
            for (int k = 0; k < code->n; k++)
                matches += code->instrs[k].kind == I_SPECIALIZED && code->instrs[k].hot == cases[i].hot;
            assert(matches == (m->optimize_instrs && indexes[j] < 64));
            m->data->len = 0;
        }
    }
}

static void check_selected_stack_invalidation(const char *directory, const char *default_path,
                                              const char *core_path) {
    Machine m;
    machine_init(&m);
    assert(include_file(&m, core_path));
    assert(include_file(&m, default_path));
    static const char *const names[] = {
        "drop", "pick", "roll", "ifte", "+", "-", "*", "/", "//", "=",
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        char source[128];
        assert(snprintf(source, sizeof source, "(%s) UNLOCK", names[i]) < (int)sizeof source);
        run(&m, source);
        uint64_t before = m.epoch;
        assert(snprintf(source, sizeof source, "0 (%s) PUSH", names[i]) < (int)sizeof source);
        run(&m, source);
        assert(m.epoch > before);
        before = m.epoch;
        assert(snprintf(source, sizeof source, "(%s) POP drop", names[i]) < (int)sizeof source);
        run(&m, source);
        assert(m.epoch > before && !m.data->len);
    }

    uint64_t before = m.epoch;
    run(&m, "1 (WORK) PUSH (WORK) DEPTH drop (WORK) CLEAR "
            "1 (pick-EXTRA) PUSH (pick-EXTRA) CLEAR");
    assert(m.epoch == before && !m.data->len);
    run(&m, "0 \"pick\" selector PUSH");
    assert(m.epoch > before);
    run(&m, "(pick) POP drop");

    run(&m, "(0 1 (pick) PUSH 0 pick) (TEST-SELECT-PICK) PUSH 42 TEST-SELECT-PICK");
    assert(m.data->len == 4 && as_num(m.data->items[0]) == 42 &&
           as_num(m.data->items[1]) == 0 && as_num(m.data->items[2]) == 0 &&
           as_num(m.data->items[3]) == 1);
    m.data->len = 0;
    run(&m, "(pick) POP drop "
            "(1 (ifte) PUSH (1) (11) (22) ifte) (TEST-SELECT-IFTE) PUSH TEST-SELECT-IFTE");
    assert(m.data->len == 4 && as_num(m.data->items[3]) == 1);
    for (int i = 0; i < 3; i++)
        assert(val_equal(m.data->items[i], list_of1(from_num(i == 0 ? 1 : i == 1 ? 11 : 22))));
    m.data->len = 0;
    run(&m, "(ifte) POP drop");

    run(&m, "((pick) CLEAR 0 pick) (TEST-SELECT-CLR) PUSH (TEST-SELECT-CLR) () catch");
    assert(m.data->len == 2 && as_num(m.data->items[0]) == 0 && is_list(m.data->items[1]));
    List *error = as_list(m.data->items[1]);
    assert(val_equal(error->items[0], wu("Existence-Error")));
    assert(val_equal(error->items[1], wu("EXECUTE")));
    m.data->len = 0;
    run(&m, "(() PICK) (pick) PUSH");

    run(&m, "((pick) LOCK (pick) CLEAR) () catch");
    assert(m.data->len == 1 && is_list(m.data->items[0]));
    error = as_list(m.data->items[0]);
    assert(val_equal(error->items[0], wu("Permission-Error")));
    assert(val_equal(error->items[1], wu("CLEAR")));
    m.data->len = 0;
    run(&m, "(pick) UNLOCK ((pick) ADD) () catch");
    assert(m.data->len == 1 && is_list(m.data->items[0]));
    error = as_list(m.data->items[0]);
    assert(val_equal(error->items[0], wu("Stack-Error")));
    assert(val_equal(error->items[1], wu("ADD")));
    m.data->len = 0;
    run(&m, "42 0 pick");
    assert(m.data->len == 2 && as_num(m.data->items[0]) == 42 && as_num(m.data->items[1]) == 42);
    m.data->len = 0;

    char path[1024], source[4096];
    assert(snprintf(path, sizeof path, "%s/selected-invalidation.bo", directory) < (int)sizeof path);
    FILE *f = fopen(path, "w");
    assert(f && fputs("(0 pick) (TEST-NESTED-PICK) PUSH TEST-NESTED-PICK 7\n", f) >= 0);
    assert(!fclose(f));
    assert(snprintf(source, sizeof source,
                    "(() PICK) \"%s\" (pick) PUSH (pick) INCLUDE 42 TEST-NESTED-PICK",
                    path) < (int)sizeof source);
    run(&m, source);
    assert(m.data->len == 4 && val_equal(m.data->items[0],
           list_of2(list_from(NULL, 0), from_op(as_list(str_list("PICK"))))));
    assert(as_num(m.data->items[1]) == 42 && as_num(m.data->items[2]) == 0 &&
           as_num(m.data->items[3]) == 7);
    assert(!remove(path));
}

static int inline_guard_count(Code *code);
static int guard_instr_count(Code *code);

static void check_warmed_redefinition(Machine *m) {
    m->data->len = 0;
    run(m, "(1) (OPT-VALUE) PUSH () (OPT-MUTATE) PUSH "
           "(OPT-VALUE OPT-MUTATE OPT-VALUE) (OPT-CALL) PUSH");
    for (int i = 0; i < 120; i++) {
        run(m, "OPT-CALL");
        assert(m->data->len == 2 && as_num(m->data->items[0]) == 1
               && as_num(m->data->items[1]) == 1);
        m->data->len = 0;
    }
    assert_compiled_op(m, "OPT-CALL");
    Code *caller = direct_op_code(m, "OPT-CALL");
    int trace_count = caller->trace_count;
    assert((trace_count != 0) == !!m->optimize_instrs);
    assert((inline_guard_count(caller) != 0) == !!m->optimize_instrs);
    run(m, "((2) (OPT-VALUE) PUSH) (OPT-MUTATE) PUSH OPT-CALL");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 1
           && as_num(m->data->items[1]) == 2);
    m->data->len = 0;
    run(m, "(OPT-MUTATE) POP drop OPT-CALL");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 2
           && as_num(m->data->items[1]) == 2);
    m->data->len = 0;
    run(m, "(OPT-VALUE) POP drop OPT-CALL");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 1
           && as_num(m->data->items[1]) == 1);
    m->data->len = 0;
    /* The first change to a definition expanded without a guard made the caller stale: it was
       rebuilt once, with guards, as the definition is volatile now. Later changes keep it. */
    Code *guarded = direct_op_code(m, "OPT-CALL");
    if (m->optimize_instrs) {
        assert(guarded != caller && guard_instr_count(guarded) > 0);
        assert(guarded->trace_count == trace_count);
    } else {
        assert(guarded == caller);
    }
    caller = guarded;
    gc_collect(m);
    assert(direct_op_code(m, "OPT-CALL") == caller);
    assert(caller->trace_count == trace_count);
    run(m, "9 (OPT-VALUE) PUSH OPT-CALL");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 9
           && as_num(m->data->items[1]) == 9);
    m->data->len = 0;
    run(m, "(OPT-VALUE) POP drop (OPT-VALUE) POP drop (OPT-CALL) () catch");
    assert(m->data->len == 1 && is_list(m->data->items[0]));
    assert(val_equal(as_list(m->data->items[0])->items[0], wu("Existence-Error")));
    m->data->len = 0;

    run(m, "(1) (OPT-VALUE) PUSH");
    m->data->len = 0;
    m->epoch++;
    run(m, "OPT-CALL");
    Code *rebuilt = direct_op_code(m, "OPT-CALL");
    assert(rebuilt && rebuilt != caller && rebuilt->prev == caller);
    gc_collect(m);
    assert(rebuilt->prev == NULL);
}

/* guard instructions: expanded calls of definitions that changed after being expanded */
static int guard_instr_count(Code *code) {
    int guards = 0;
    assert(code);
    for (int i = 0; i < code->n; i++)
        guards += code->instrs[i].kind == I_INLINE_GUARD;
    return guards;
}

/* expanded calls: guarded, or unguarded regions (no instruction) */
static int inline_guard_count(Code *code) {
    return guard_instr_count(code) + code->region_count;
}

/* the items of the definitions expanded in code */
static int expanded_item_count(Code *code) {
    int items = 0;
    for (int i = 0; i < code->n; i++)
        if (code->instrs[i].kind == I_INLINE_GUARD)
            items += (int)as_list(code->instrs[i].expected)->len;
    Region *regions = (Region *)((char *)&code->instrs[code->n + 1] +
                                 (size_t)code->trace_count * sizeof(TraceFrame));
    for (int r = 0; r < code->region_count; r++)
        items += (int)as_list(regions[r].expected)->len;
    return items;
}

static int pause_inline_test(Machine *m, Val *args) {
    (void)args;
    m->paused = 1;
    return 0;
}

static void check_inline_limits(Machine *m) {
    char source[4096], name[64];
    for (int items = 32; items <= 33; items++) {
        size_t used = (size_t)snprintf(source, sizeof source, "(");
        for (int i = 0; i < items; i++) {
            assert(used < sizeof source);
            used += (size_t)snprintf(source + used, sizeof source - used, "7 ");
        }
        assert(used < sizeof source);
        assert(snprintf(source + used, sizeof source - used,
                        ") (LIMIT-LEAF) PUSH (LIMIT-LEAF) (LIMIT-CALL) PUSH LIMIT-CALL")
               < (int)(sizeof source - used));
        m->data->len = 0;
        run(m, source);
        assert(m->data->len == (size_t)items);
        for (int i = 0; i < items; i++) assert(as_num(m->data->items[i]) == 7);
        Code *code = direct_op_code(m, "LIMIT-CALL");
        int guards = m->optimize_instrs && items == 32;
        assert(inline_guard_count(code) == guards);
        assert(code->n == (guards ? 32 + guard_instr_count(code) : 1));
    }

    run(m, "(LIMIT-LEAF) POP () DROP");
    for (int calls = 8; calls <= 9; calls++) {
        size_t used = (size_t)snprintf(source, sizeof source, "(");
        for (int i = 0; i < calls; i++) {
            assert(used < sizeof source);
            used += (size_t)snprintf(source + used, sizeof source - used, "LIMIT-LEAF ");
        }
        assert(used < sizeof source);
        assert(snprintf(source + used, sizeof source - used,
                        ") (LIMIT-BUDGET) PUSH LIMIT-BUDGET")
               < (int)(sizeof source - used));
        m->data->len = 0;
        run(m, source);
        assert(m->data->len == (size_t)calls * 32);
        Code *code = direct_op_code(m, "LIMIT-BUDGET");
        assert(inline_guard_count(code) == (m->optimize_instrs ? 8 : 0));
        assert(code->n == (m->optimize_instrs ? 256 + guard_instr_count(code) + calls - 8 : calls));
        if (calls == 9) {
            m->data->len = 0;
            run(m, "(9) (LIMIT-LEAF) PUSH LIMIT-BUDGET");
            assert(m->data->len == 9);
            for (int i = 0; i < calls; i++) assert(as_num(m->data->items[i]) == 9);
        }
    }
    run(m, "(LIMIT-LEAF) POP () DROP "
           "(LIMIT-LEAF LIMIT-LEAF LIMIT-LEAF LIMIT-LEAF LIMIT-LEAF "
           "LIMIT-LEAF LIMIT-LEAF LIMIT-LEAF LIMIT-LEAF) (LIMIT-NESTED) PUSH "
           "(LIMIT-NESTED LIMIT-NESTED) (LIMIT-NESTED-CALL) PUSH");
    m->data->len = 0;
    run(m, "LIMIT-NESTED-CALL");
    assert(m->data->len == 18 * 32);
    Code *nested = direct_op_code(m, "LIMIT-NESTED-CALL");
    assert(inline_guard_count(nested) == (m->optimize_instrs ? 9 : 0));
    /* two calls stay calls; each expanded op becomes its body, plus a guard if it has one */
    int expanded_items = expanded_item_count(nested);
    assert(nested->n == 2 + expanded_items - inline_guard_count(nested) +
                        guard_instr_count(nested));
    assert(nested->trace_count == inline_guard_count(nested));

    for (int depth = 6; depth <= 7; depth++) {
        assert(snprintf(source, sizeof source, "(11) (LIMIT-D%d-0) PUSH", depth)
               < (int)sizeof source);
        run(m, source);
        for (int i = 1; i < depth; i++) {
            assert(snprintf(source, sizeof source,
                            "(LIMIT-D%d-%d) (LIMIT-D%d-%d) PUSH", depth, i - 1, depth, i)
                   < (int)sizeof source);
            run(m, source);
        }
        assert(snprintf(name, sizeof name, "LIMIT-DEPTH-%d", depth) < (int)sizeof name);
        assert(snprintf(source, sizeof source,
                        "(LIMIT-D%d-%d) (%s) PUSH %s", depth, depth - 1, name, name)
               < (int)sizeof source);
        m->data->len = 0;
        run(m, source);
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
        Code *code = direct_op_code(m, name);
        int guards = m->optimize_instrs && depth == 6 ? 6 : 0;
        assert(inline_guard_count(code) == guards);
        assert(code->n == guard_instr_count(code) + 1);
    }

    static const Native pause = {"LIMIT-PAUSE", 0, 1, pause_inline_test};
    run(m, "() (LIMIT-PAUSE) PUSH (LIMIT-PAUSE) POP () DROP");
    direct_op_stack(m, pause.name)->native = &pause;
    run(m, "(LIMIT-SELF) (LIMIT-SELF) PUSH "
           "(LIMIT-B) (LIMIT-A) PUSH (LIMIT-A) (LIMIT-B) PUSH");
    for (int mutual = 0; mutual <= 1; mutual++) {
        size_t depth = m->ctl_len;
        assert(snprintf(source, sizeof source, "(LIMIT-PAUSE %s) (LIMIT-CYCLE) PUSH LIMIT-CYCLE",
                        mutual ? "LIMIT-A" : "LIMIT-SELF") < (int)sizeof source);
        run(m, source);
        assert(m->paused);
        Code *code = direct_op_code(m, "LIMIT-CYCLE");
        int guards = m->optimize_instrs ? mutual + 1 : 0;
        assert(inline_guard_count(code) == guards);
        assert(code->n == guard_instr_count(code) + 2 && code->instrs[code->n - 1].kind == I_SITE);
        m->ctl_len = depth;
        m->paused = 0;
    }

    /* nested lists compile to jumps as operands of literal control flow, and are pushed as data
       otherwise: neither keeps a definition out */
    run(m, "((1) (11) (22) ifte) (LIMIT-BRANCH) PUSH ((7) (8) (9) drop drop) (LIMIT-DATA) PUSH "
           "(LIMIT-BRANCH LIMIT-DATA) (LIMIT-CONTROL) PUSH");
    m->data->len = 0;
    run(m, "LIMIT-CONTROL");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 11 && is_list(m->data->items[1]));
    Code *control = direct_op_code(m, "LIMIT-CONTROL");
    int branches = 0;
    for (int i = 0; i < control->n; i++) branches += control->instrs[i].kind == I_BR;
    assert(inline_guard_count(control) == (m->optimize_instrs ? 2 : 0));
    assert(branches == (m->optimize_instrs ? 1 : 0));
    assert(control->instrs[control->n - 1].kind == (m->optimize_instrs ? I_SPECIALIZED : I_SITE));

    /* a pure primitive does not keep a definition out: it runs in place, as an ordinary call */
    run(m, "(() UNIT () UNCONSL) (LIMIT-LEAF-UNIT) PUSH (5 LIMIT-LEAF-UNIT) (LIMIT-LEAF-CALL) PUSH");
    m->data->len = 0;
    run(m, "LIMIT-LEAF-CALL");
    assert(m->data->len == 2 && is_list(m->data->items[0]) && !as_list(m->data->items[0])->len &&
           is_list(m->data->items[1]) && as_list(m->data->items[1])->len == 1 &&
           as_num(as_list(m->data->items[1])->items[0]) == 5); /* () (5): the head as a unit */
    Code *leaf = direct_op_code(m, "LIMIT-LEAF-CALL");
    assert(inline_guard_count(leaf) == (m->optimize_instrs ? 1 : 0));
    int leaf_sites = 0;
    for (int i = 0; i < leaf->n; i++)
        leaf_sites += leaf->instrs[i].kind == I_SITE && leaf->instrs[i].st &&
                      leaf->instrs[i].st->native;
    assert(leaf_sites == (m->optimize_instrs ? 2 : 0));
    m->data->len = 0;

    /* control flow adds no expansion depth: at the end of a chain of six, it still compiles to
       jumps (it did not when the depth limit counted it) */
    for (int depth = 5; depth <= 6; depth++) {
        assert(snprintf(source, sizeof source, "((1) (12) (0) ifte) (LIMIT-J%d-0) PUSH", depth)
               < (int)sizeof source);
        run(m, source);
        for (int i = 1; i < depth; i++) {
            assert(snprintf(source, sizeof source,
                            "(LIMIT-J%d-%d) (LIMIT-J%d-%d) PUSH", depth, i - 1, depth, i)
                   < (int)sizeof source);
            run(m, source);
        }
        assert(snprintf(name, sizeof name, "LIMIT-JUMP-%d", depth) < (int)sizeof name);
        assert(snprintf(source, sizeof source,
                        "(LIMIT-J%d-%d) (%s) PUSH %s", depth, depth - 1, name, name)
               < (int)sizeof source);
        m->data->len = 0;
        run(m, source);
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 12);
        Code *code = direct_op_code(m, name);
        assert(inline_guard_count(code) == (m->optimize_instrs ? depth : 0));
        int branches = 0;
        for (int i = 0; i < code->n; i++) branches += code->instrs[i].kind == I_BR;
        assert(branches == (m->optimize_instrs ? 1 : 0));
    }

    /* Literal control flow nested inside one definition compiles to jumps down to the nesting
       limit: the definition's body compiles at nesting 1 and its k-th nested ifte at k, which must
       stay below 16. One level deeper, the innermost operands would be data, so the definition
       stays a call. */
    for (int levels = 15; levels <= 16; levels++) {
        size_t used = (size_t)snprintf(source, sizeof source, "(");
        for (int i = 0; i < levels; i++)
            used += (size_t)snprintf(source + used, sizeof source - used, "(1) (");
        used += (size_t)snprintf(source + used, sizeof source - used, "13");
        for (int i = 0; i < levels; i++)
            used += (size_t)snprintf(source + used, sizeof source - used, ") (0) ifte");
        assert(snprintf(source + used, sizeof source - used,
                        ") (LIMIT-NEST-%d) PUSH (LIMIT-NEST-%d) (LIMIT-NEST-CALL-%d) PUSH "
                        "LIMIT-NEST-CALL-%d", levels, levels, levels, levels)
               < (int)(sizeof source - used));
        m->data->len = 0;
        run(m, source);
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 13);
        assert(snprintf(name, sizeof name, "LIMIT-NEST-CALL-%d", levels) < (int)sizeof name);
        Code *code = direct_op_code(m, name);
        assert(inline_guard_count(code) == (m->optimize_instrs && levels == 15 ? 1 : 0));
    }

    /* Each level calls the one below 32 times. The eligibility check of a site that reaches the
       top would visit 32^5 definitions: its build gives up instead, and the site stays a call. */
    run(m, "(1 () DROP) (LIMIT-W0) PUSH");
    for (int level = 1; level <= 5; level++) {
        size_t used = (size_t)snprintf(source, sizeof source, "(");
        for (int i = 0; i < 32; i++)
            used += (size_t)snprintf(source + used, sizeof source - used, "LIMIT-W%d ", level - 1);
        assert(snprintf(source + used, sizeof source - used, ") (LIMIT-W%d) PUSH", level)
               < (int)(sizeof source - used));
        run(m, source);
    }
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    m->data->len = 0;
    run(m, "((0) (LIMIT-W5) () ifte 7) (LIMIT-WIDE) PUSH LIMIT-WIDE");
    clock_gettime(CLOCK_MONOTONIC, &end);
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 7);
    assert(inline_guard_count(direct_op_code(m, "LIMIT-WIDE")) == 0);
    assert((double)(end.tv_sec - start.tv_sec) + (double)(end.tv_nsec - start.tv_nsec) / 1e9 < 1.0);
    m->data->len = 0;
}

static int inline_gc_nested;

static int collect_active_inline_test(Machine *m, Val *args) {
    (void)args;
    if (inline_gc_nested) return 0;
    inline_gc_nested = 1;
    Code *active = direct_op_code(m, "GC-INLINE-CALL");
    int running = 0;
    for (size_t i = 0; i < m->ctl_len; i++)
        running |= m->ctl[i].kind == FR_CODE && m->ctl[i].code == active;
    assert(running);
    run(m, "(GC-INLINE-LEAF) DELETE (2 () ADD) (GC-INLINE-LEAF) PUSH");
    for (int rebuild = 0; rebuild < 4; rebuild++) {
        m->epoch++;
        run(m, "0 GC-INLINE-CALL () DROP");
        Code *current = direct_op_code(m, "GC-INLINE-CALL");
        assert(current != active);
        gc_collect(m);
        assert(current->prev == active && active->prev == NULL);
        for (int i = 0; i < 1000; i++) {
            (void)str_list("BAD");
            (void)list_of1(from_num(999));
            (void)list_from(NULL, 0);
        }
        if (m->optimize_instrs) {
            assert(inline_guard_count(active) == 2);
            Val expected = list_from((Val[]){
                from_num(1), list_from(NULL, 0), from_op(as_list(str_list("ADD")))
            }, 3);
            for (int i = 0; i < active->n; i++) {
                if (active->instrs[i].kind == I_INLINE_GUARD)
                    assert(val_equal(active->instrs[i].expected, expected));
            }
            Region *regions = (Region *)((char *)&active->instrs[active->n + 1] +
                                         (size_t)active->trace_count * sizeof(TraceFrame));
            for (int r = 0; r < active->region_count; r++)
                assert(val_equal(regions[r].expected, expected));
            TraceFrame *traces = (TraceFrame *)&active->instrs[active->n + 1];
            assert(active->trace_count == 2);
            Val name = from_op(as_list(str_list("GC-INLINE-LEAF")));
            for (int i = 0; i < active->trace_count; i++) {
                assert(val_equal(traces[i].program, expected));
                assert(val_equal(traces[i].name, name));
            }
        }
    }
    inline_gc_nested = 0;
    return 0;
}

static void spush_test(Machine *m, Val v) {
    if (m->data->len == m->data->cap) {
        m->data->cap = m->data->cap ? m->data->cap * 2 : 16;
        m->data->items = realloc(m->data->items, m->data->cap * sizeof(Val));
    }
    m->data->items[m->data->len++] = v;
}

static void root_add_test(Machine *m, Val v) {
    assert(m->nroots < m->roots_cap);
    m->roots[m->nroots++] = v;
}

/* every cached selector leads to the stack its name selects */
static int selector_cache_entries(Machine *m) {
    int entries = 0;
    for (int i = 0; i < SELECTOR_CACHE_SIZE; i++) {
        if (!m->selector_cache[i].selector) continue;
        assert(val_equal(m->selector_cache[i].stack->key, from_list(m->selector_cache[i].selector)));
        entries++;
    }
    return entries;
}

static int selector_cached(Machine *m, Val selector) {
    for (int i = 0; i < SELECTOR_CACHE_SIZE; i++)
        if (m->selector_cache[i].selector == as_list(selector)) return 1;
    return 0;
}

/* run code with value and then selector below it on the data stack */
static void run_with(Machine *m, Val value, Val selector, const char *code) {
    m->data->len = 0;
    if (value) spush_test(m, value);
    spush_test(m, selector);
    run(m, code);
}

static int has_dep(Stack *s, Code *c) {
    for (uint32_t k = 0; k < s->deps_len; k++)
        if (s->deps[k] == c) return 1;
    return 0;
}

/* A definition expanded without a guard: its first change invalidates the code that expanded it,
   and only that code; it is guarded from then on. */
static void check_sealed_invalidation(Machine *m) {
    m->data->len = 0;
    run(m, "(1 () ADD) (TI-INC) PUSH (2 () ADD) (TI-OTHER) PUSH (TI-INC) (TI-A) PUSH "
           "(TI-OTHER) (TI-B) PUSH 0 TI-A TI-B () DROP");
    Code *a = direct_op_code(m, "TI-A"), *b = direct_op_code(m, "TI-B");
    Stack *inc = direct_op_stack(m, "TI-INC"), *other = direct_op_stack(m, "TI-OTHER");
    if (!m->optimize_instrs) {
        assert(!a->region_count && !inc->sealed);
        m->data->len = 0;
        return;
    }
    assert(a->region_count == 1 && b->region_count == 1 && !guard_instr_count(a));
    assert(inc->sealed && has_dep(inc, a) && !has_dep(inc, b) && has_dep(other, b));
    uint64_t epoch = m->epoch;
    run(m, "(3 () ADD) (TI-INC) PUSH");
    assert(a->epoch == CODE_INVALID && b->epoch == epoch && m->epoch == epoch);
    assert(!inc->sealed && inc->volatile_def && !inc->deps_len && !inc->invalidates_code);
    m->data->len = 0;
    run(m, "0 TI-A 0 TI-B");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 3 && as_num(m->data->items[1]) == 2);
    Code *guarded = direct_op_code(m, "TI-A");
    assert(guarded != a && guard_instr_count(guarded) == 1 && !guarded->region_count);
    assert(direct_op_code(m, "TI-B") == b);
    /* a later change invalidates nothing: the guard sees it */
    run(m, "(4 () ADD) (TI-INC) PUSH");
    assert(guarded->epoch == m->epoch);
    m->data->len = 0;
    run(m, "0 TI-A");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 4);
    /* a collection may free code: the lists are made again from the code that is left */
    m->data->len = 0;
    gc_collect(m);
    assert(has_dep(other, b) && !inc->deps_len);
}

static void check_selector_cache(Machine *m) {
    Machine other;
    machine_init(&other);
    Val selector = list_of1(from_op(as_list(str_list("SEL-CACHE"))));
    root_add_test(m, selector);
    /* the same selector list resolves to each machine's own stack */
    run_with(m, from_num(5), selector, "PUSH");
    run_with(&other, from_num(7), selector, "PUSH");
    run_with(m, from_num(6), selector, "PUSH");
    assert(selector_cached(m, selector) && selector_cached(&other, selector));
    run_with(m, 0, selector, "SNAPSHOT");
    assert(m->data->len == 1 && as_list(m->data->items[0])->len == 2 &&
           as_num(as_list(m->data->items[0])->items[1]) == 6);
    run_with(&other, 0, selector, "SNAPSHOT");
    assert(other.data->len == 1 && as_list(other.data->items[0])->len == 1 &&
           as_num(as_list(other.data->items[0])->items[0]) == 7);
    /* deleted, then made again, through the cached selector */
    run_with(m, 0, selector, "DELETE");
    run_with(m, 0, selector, "EXISTS");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 0);
    run_with(m, from_num(8), selector, "PUSH");
    run_with(m, 0, selector, "SNAPSHOT");
    assert(m->data->len == 1 && as_list(m->data->items[0])->len == 1 &&
           as_num(as_list(m->data->items[0])->items[0]) == 8);
    /* a collection may free a list and reuse its address: the cache is emptied before its next
       use, and holds only what was looked up since */
    assert(selector_cache_entries(m) > 0);
    m->data->len = 0;
    gc_collect(m);
    assert(m->selector_cache_gc != gc_count);
    run(m, "(SEL-CACHE-NONE) DEPTH () DROP"); /* a lookup that finds nothing is not kept */
    assert(m->selector_cache_gc == gc_count && selector_cache_entries(m) == 0);
    run(m, "5 (SEL-CACHE-OTHER) PUSH");
    assert(m->selector_cache_gc == gc_count && !selector_cached(m, selector));
    assert(selector_cache_entries(m) == 1);
    run_with(m, 0, selector, "SNAPSHOT");
    assert(m->data->len == 1 && as_list(m->data->items[0])->len == 1);
    assert(selector_cache_entries(m) == 2);
    m->data->len = 0;
}

static void check_active_inline_gc(Machine *m) {
    static const Native collect = {"GC-INLINE-COLLECT", 0, 1, collect_active_inline_test};
    run(m, "() (GC-INLINE-COLLECT) PUSH (GC-INLINE-COLLECT) POP () DROP");
    direct_op_stack(m, collect.name)->native = &collect;
    m->data->len = 0;
    run(m, "(1 () ADD) (GC-INLINE-LEAF) PUSH "
           "(GC-INLINE-LEAF GC-INLINE-COLLECT GC-INLINE-LEAF) (GC-INLINE-CALL) PUSH");
    run(m, "0 GC-INLINE-CALL");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 3);
    Code *current = direct_op_code(m, "GC-INLINE-CALL");
    assert(current->prev);
    gc_collect(m);
    assert(current->prev == NULL);
    m->data->len = 0;
}

static void check_warmed_control_redefinition(Machine *m) {
    m->data->len = 0;
    run(m, "(1) (11) (22) () IFTE (0) (11) (22) () IFTE");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 11
           && as_num(m->data->items[1]) == 22);
    m->data->len = 0;
    run(m, "(1) (OPT-WORK) PUSH (11) (OPT-WORK) PUSH "
           "(22) (OPT-WORK) PUSH (OPT-WORK) IFTE (OPT-WORK) POP");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
    m->data->len = 0;
    run(m, "((1) (11) (22) IFTE) () catch");
    assert(m->data->len == 4 && is_list(m->data->items[3]));
    assert(val_equal(m->data->items[0], list_of1(from_num(1))));
    assert(val_equal(m->data->items[1], list_of1(from_num(11))));
    assert(val_equal(m->data->items[2], list_of1(from_num(22))));
    assert(val_equal(as_list(m->data->items[3])->items[0], wu("Type-Error")));
    m->data->len = 0;
    run(m, "() (OPT-BRANCH-TOGGLE) PUSH "
           "(0 1 + drop OPT-BRANCH-TOGGLE (1) (11) (22) () IFTE) (OPT-BRANCH) PUSH");
    for (int i = 0; i < 120; i++) {
        run(m, "OPT-BRANCH");
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
        m->data->len = 0;
    }
    assert_compiled_op(m, "OPT-BRANCH");
    Code *code = direct_op_code(m, "OPT-BRANCH");
    for (int i = 0; i < code->n; i++) assert(code->instrs[i].kind != I_IFTE_GUARD);
}

static void check_warmed_wrapper_ifte(Machine *m) {
    m->data->len = 0;
    run(m, "() (WIFTE-TOGGLE) PUSH "
           "(0 1 + drop WIFTE-TOGGLE (1) (11) (22) ifte) (WIFTE-CALL) PUSH "
           "((0) (11) (22) ifte) (WIFTE-FALSE) PUSH "
           "((() (11) (22) ifte) () catch) (WIFTE-EMPTY) PUSH "
           "(((\"bad\") (11) (22) ifte) () catch) (WIFTE-TYPE) PUSH");
    for (int i = 0; i < 120; i++) {
        run(m, "WIFTE-CALL WIFTE-FALSE");
        assert(m->data->len == 2 && as_num(m->data->items[0]) == 11
               && as_num(m->data->items[1]) == 22);
        m->data->len = 0;
    }
    Code *code = direct_op_code(m, "WIFTE-CALL");
    assert(code);
    int guards = 0;
    for (int i = 0; i < code->n; i++) guards += code->instrs[i].kind == I_IFTE_GUARD;
    assert(guards == (m->optimize_instrs ? 1 : 0));
    gc_collect(m);

    run(m, "WIFTE-EMPTY");
    assert(m->data->len == 1 && is_list(m->data->items[0]));
    List *error = as_list(m->data->items[0]);
    assert(val_equal(error->items[0], wu("Stack-Error")));
    assert(val_equal(error->items[1], wu("IFTE")));
    m->data->len = 0;
    run(m, "WIFTE-TYPE");
    assert(m->data->len == 2 && val_equal(m->data->items[0], str_list("bad")));
    error = as_list(m->data->items[1]);
    assert(val_equal(error->items[0], wu("Type-Error")));
    assert(val_equal(error->items[1], wu("IFTE")));
    assert(val_equal(error->items[2], list_of1(str_list("bad"))));
    m->data->len = 0;

    run(m, "((99) (ifte) PUSH) (WIFTE-TOGGLE) PUSH WIFTE-CALL");
    assert(m->data->len == 4 && as_num(m->data->items[3]) == 99);
    assert(val_equal(m->data->items[0], list_of1(from_num(1))));
    assert(val_equal(m->data->items[1], list_of1(from_num(11))));
    assert(val_equal(m->data->items[2], list_of1(from_num(22))));
    m->data->len = 0;
    run(m, "(ifte) POP drop (WIFTE-TOGGLE) POP drop WIFTE-CALL");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
    m->data->len = 0;

    run(m, "((() PICK) (pick) PUSH) (WIFTE-TOGGLE) PUSH WIFTE-CALL");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
    m->data->len = 0;
    run(m, "(pick) POP drop (WIFTE-TOGGLE) POP drop "
           "(((99) (ifte) PUSH 1) (11) (22) ifte) (WIFTE-CONDITION) PUSH "
           "WIFTE-CONDITION");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
    m->data->len = 0;
    run(m, "(ifte) POP drop");

    run(m, "((ifte) POP drop) (WIFTE-TOGGLE) PUSH (WIFTE-CALL) () catch");
    assert(m->data->len == 4);
    assert(val_equal(m->data->items[0], list_of1(from_num(1))));
    assert(val_equal(m->data->items[1], list_of1(from_num(11))));
    assert(val_equal(m->data->items[2], list_of1(from_num(22))));
    error = as_list(m->data->items[3]);
    assert(val_equal(error->items[0], wu("Existence-Error")));
    assert(val_equal(error->items[1], wu("EXECUTE")));
    assert(val_equal(error->items[2],
                     list_of1(list_of1(from_op(as_list(str_list("ifte")))))));
    m->data->len = 0;
    run(m, "(() IFTE) (ifte) PUSH (WIFTE-TOGGLE) POP drop WIFTE-CALL");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
    m->data->len = 0;

    run(m, "(99) (ifte) PUSH ((1) (11) (22) ifte) (WIFTE-REPLACED) PUSH "
           "WIFTE-REPLACED");
    assert(m->data->len == 4 && as_num(m->data->items[3]) == 99);
    code = direct_op_code(m, "WIFTE-REPLACED");
    assert(code);
    for (int i = 0; i < code->n; i++) assert(code->instrs[i].kind != I_IFTE_GUARD);
    m->data->len = 0;
    run(m, "(ifte) POP drop WIFTE-REPLACED");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 11);
    m->data->len = 0;

    run(m, "(((1) (0) (1) ifte) (11) (22) ifte) (WIFTE-NESTED) PUSH WIFTE-NESTED");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 22);
    code = direct_op_code(m, "WIFTE-NESTED");
    assert(code);
    guards = 0;
    for (int i = 0; i < code->n; i++) guards += code->instrs[i].kind == I_IFTE_GUARD;
    assert(guards == (m->optimize_instrs ? 2 : 0));
    m->data->len = 0;
}

static void check_warmed_apply_selectors(Machine *m) {
    m->data->len = 0;
    run(m, "(3) (OPT-APPLY-NAMED) PUSH (OPT-APPLY-NAMED) (OPT-KEY) PUSH "
           "((OPT-KEY) POP dup (OPT-KEY) PUSH) (OPT-GET-KEY) PUSH");
    for (int i = 0; i < 120; i++) {
        run(m, "OPT-GET-KEY () APPLY");
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 3);
        m->data->len = 0;
    }
    run(m, "(OPT-GET-KEY APPLY 0 1 + drop) (OPT-APPLY-CALL) PUSH "
           "(() APPLY 0 1 + drop) (OPT-DEFAULT-APPLY) PUSH");
    for (int i = 0; i < 120; i++) {
        run(m, "(7) OPT-GET-KEY PUSH OPT-APPLY-CALL OPT-GET-KEY POP (8) OPT-DEFAULT-APPLY");
        assert(m->data->len == 2 && as_num(m->data->items[0]) == 7
               && as_num(m->data->items[1]) == 8);
        m->data->len = 0;
    }
    assert_compiled_op(m, "OPT-APPLY-CALL");
    assert_compiled_op(m, "OPT-DEFAULT-APPLY");
    run(m, "OPT-GET-KEY OPT-DEFAULT-APPLY ((4 5)) OPT-DEFAULT-APPLY");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 3);
    assert(val_equal(m->data->items[1], list_of2(from_num(4), from_num(5))));
    m->data->len = 0;
    run(m, "(77) (OPT-APPLY-OP) PUSH (OPT-APPLY-OP) OPT-DEFAULT-APPLY "
           "() OPT-DEFAULT-APPLY");
    assert(m->data->len == 1 && as_num(m->data->items[0]) == 77);
    m->data->len = 0;
    run(m, "(8 OPT-DEFAULT-APPLY) () catch");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 8);
    assert(val_equal(as_list(m->data->items[1])->items[0], wu("Type-Error")));
    m->data->len = 0;

    run(m, "() (OPT-APPLY-TOGGLE) PUSH "
           "(OPT-APPLY-TOGGLE (7) () APPLY 0 1 + drop) (OPT-APPLY-HOT) PUSH");
    for (int i = 0; i < 120; i++) {
        run(m, "OPT-APPLY-HOT");
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 7);
        m->data->len = 0;
    }
    assert_compiled_op(m, "OPT-APPLY-HOT");
}

static void check_op_execution(Machine *m) {
    m->data->len = 0;
    run_ops(m, "(OP 2 3) unconsl consl (1 2 OP) unconsr consr");
    Val op = from_op(as_list(str_list("OP")));
    Val left[] = {op, from_num(2), from_num(3)};
    Val right[] = {from_num(1), from_num(2), op};
    assert(m->data->len == 2);
    assert(val_equal(m->data->items[0], list_from(left, 3)));
    assert(val_equal(m->data->items[1], list_from(right, 3)));
    m->data->len = 0;
    run_ops(m, "\"OP\" selector name (42) unittype ((1 2)) unittype (OP) unittype");
    assert(m->data->len == 4 && val_equal(m->data->items[0], str_list("OP")));
    for (int i = 0; i < 3; i++) assert(as_num(m->data->items[i + 1]) == i);
    m->data->len = 0;
    run_ops(m, "(17) (OP) PUSH \"OP\" selector apply 1 2 \"+\" selector apply");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 17 && as_num(m->data->items[1]) == 3);
    m->data->len = 0;
    run_ops(m, "(\"a b\" selector) () catch");
    assert(m->data->len == 2 && val_equal(m->data->items[0], str_list("a b")));
    assert(val_equal(as_list(m->data->items[1])->items[0], wu("Representation-Error")));
    m->data->len = 0;
    run_ops(m, "(NOT-DEFINED) () catch");
    assert(m->data->len == 1 && is_list(m->data->items[0]));
    List *error = as_list(m->data->items[0]);
    assert(val_equal(error->items[0], wu("Existence-Error")));
    assert(val_equal(error->items[1], wu("EXECUTE")));
    Val unknown = from_op(as_list(str_list("NOT-DEFINED")));
    assert(val_equal(error->items[2], list_of1(list_of1(unknown))));
    m->data->len = 0;
    run_ops(m, "((DROP) UNLOCK) () catch (DROP) LOCKED");
    assert(m->data->len == 2 && as_num(m->data->items[1]) == 1);
    error = as_list(m->data->items[0]);
    assert(val_equal(error->items[0], wu("Permission-Error")));
    assert(val_equal(error->items[1], wu("UNLOCK")));
    m->data->len = 0;
    run_ops(m, "(0 pick) () catch");
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 0);
    assert(val_equal(as_list(m->data->items[1])->items[0], wu("Stack-Error")));
    m->data->len = 0;
    Val plus = from_op(as_list(str_list("+")));
    Val items[] = {from_num(0), from_num(1), plus, from_num(1), plus};
    Val program = list_from(items, 5);
    assert(m->nroots < m->roots_cap);
    m->roots[m->nroots++] = program;
    for (int i = 0; i < 120; i++) {
        m->data->len = 0;
        machine_run(m, program);
        assert(m->data->len == 1 && as_num(m->data->items[0]) == 2);
    }
    assert(as_list(program)->code);
    int adds = 0;
    for (int i = 0; i < as_list(program)->code->n; i++)
        adds += as_list(program)->code->instrs[i].kind == I_SPECIALIZED &&
                as_list(program)->code->instrs[i].hot == H_ADD;
    assert(adds == (m->optimize_instrs ? 2 : 0));
    m->nroots--;
    m->data->len = 0;
    run_ops(m, "1 dup");
    Code *dup_code = direct_op_code(m, "dup");
    int picks = 0;
    for (int i = 0; dup_code && i < dup_code->n; i++)
        picks += dup_code->instrs[i].kind == I_SPECIALIZED &&
                 dup_code->instrs[i].hot == H_PICKK;
    assert((picks != 0) == !!m->optimize_instrs);
    assert(m->data->len == 2 && as_num(m->data->items[0]) == 1 && as_num(m->data->items[1]) == 1);
    m->data->len = 0;
}

static void check_error_locations(Machine *m) {
    m->data->len = 0;
    run_ops(m, "(1 2 ADD) () catch");
    assert(m->data->len == 3 && as_num(m->data->items[0]) == 1 &&
           as_num(m->data->items[1]) == 2 && is_list(m->data->items[2]));
    List *error = as_list(m->data->items[2]);
    assert(val_equal(error->items[0], wu("Type-Error")));
    assert(val_equal(error->items[1], wu("ADD")));

    m->data->len = 0;
    run_ops(m, "(IFTE) () catch");
    assert(m->data->len == 1 && is_list(m->data->items[0]));
    error = as_list(m->data->items[0]);
    assert(val_equal(error->items[0], wu("Stack-Error")));
    assert(val_equal(error->items[1], wu("IFTE")));

    m->data->len = 0;
    run_ops(m, "(SELECTOR) () catch");
    assert(m->data->len == 1 && is_list(m->data->items[0]));
    error = as_list(m->data->items[0]);
    assert(val_equal(error->items[0], wu("Stack-Error")));
    assert(val_equal(error->items[1], wu("SELECTOR")));

    m->data->len = 0;
    run_ops(m, "(NOT-DEFINED) () catch");
    assert(m->data->len == 1 && is_list(m->data->items[0]));
    error = as_list(m->data->items[0]);
    assert(val_equal(error->items[0], wu("Existence-Error")));
    assert(val_equal(error->items[1], wu("EXECUTE")));
    m->data->len = 0;
}

static void check_unit_callbacks(Machine *m) {
    m->data->len = 0;
    run_ops(m,
        "(OP 2 3) () map (1 2 3) (apply 1 + unit) map "
        "(1 2 3) 0 (apply +) foldl (1 2 3) 0 (swap apply swap -) foldr "
        "(OP A) () (swap consl) foldr (1 OP 3) 2 nth (OP) (1 OP 2) in");
    Val op = from_op(as_list(str_list("OP")));
    Val a = from_op(as_list(str_list("A")));
    Val first[] = {op, from_num(2), from_num(3)};
    Val second[] = {from_num(2), from_num(3), from_num(4)};
    assert(m->data->len == 7);
    assert(val_equal(m->data->items[0], list_from(first, 3)));
    assert(val_equal(m->data->items[1], list_from(second, 3)));
    assert(as_num(m->data->items[2]) == 6);
    assert(as_num(m->data->items[3]) == 2);
    assert(val_equal(m->data->items[4], list_of2(op, a)));
    assert(val_equal(m->data->items[5], list_of1(op)));
    assert(as_num(m->data->items[6]) == 1);
    m->data->len = 0;
    run_ops(m, "((1) (apply 1 +) map) () catch");
    assert(m->data->len && is_list(m->data->items[m->data->len - 1]));
    assert(val_equal(as_list(m->data->items[m->data->len - 1])->items[0],
                     wu("Type-Error")));
    m->data->len = 0;
}

static void check_standard_library_operations(Machine *m) {
    run_ops(m, "5 unit (A B) unit 0 (dup 5 <) (1 +) loop "
                 "5 ((dup 0 =) (drop 1) (dup 1 - rec *) ifte) lambda "
                 "() 0 (dup 3 =) (1 +) unfoldl "
                 "() 0 (dup 3 =) (1 +) unfoldr");
    Val a = from_op(as_list(str_list("A")));
    Val b = from_op(as_list(str_list("B")));
    Val left[] = {from_num(3), from_num(2), from_num(1)};
    Val right[] = {from_num(1), from_num(2), from_num(3)};
    assert(m->data->len == 6);
    assert(val_equal(m->data->items[0], list_of1(from_num(5))));
    assert(val_equal(m->data->items[1], list_of1(list_of2(a, b))));
    assert(as_num(m->data->items[2]) == 5 && as_num(m->data->items[3]) == 120);
    assert(val_equal(m->data->items[4], list_from(left, 3)));
    assert(val_equal(m->data->items[5], list_from(right, 3)));
    m->data->len = 0;

    FILE *input = tmpfile(), *output = tmpfile();
    assert(input && output);
    assert(fputs("Hi!", input) >= 0);
    rewind(input);
    Stream saved_in = m->streams[0], saved_out = m->streams[1];
    m->streams[0] = (Stream){input, 0};
    m->streams[1] = (Stream){output, 0};
    run_ops(m, "\"hi!\" emits 3 0 gets "
                 "(99) (SIDE) PUSH ((SIDE) emits) () catch "
                 "((SIDE) 1 puts) () catch");
    assert(m->data->len >= 3 && val_equal(m->data->items[0], str_list("Hi!")));
    int errors = 0;
    for (size_t i = 1; i < m->data->len; i++) {
        Val v = m->data->items[i];
        if (is_list(v) && as_list(v)->len &&
            val_equal(as_list(v)->items[0], wu("Type-Error"))) errors++;
        assert(!is_num(v) || as_num(v) != 99);
    }
    assert(errors == 2);
    m->data->len = 0;
    run_ops(m, "(99) (OP) PUSH (OP \"OP\" (OP) (+ op text π) (1 (2 3) ()) -5 2.5) "
                 "emit nl (OP (1 +) \"OP\" selector name) emit nl "
                 "(OP (1 +) \"OP\") ps");
    assert(m->data->len == 1);
    fflush(output);
    rewind(output);
    char buffer[256] = {0};
    size_t count = fread(buffer, 1, sizeof buffer - 1, output);
    assert(!ferror(output));
    buffer[count] = '\0';
    assert(!strcmp(buffer, "hi!(OP (79 80) (OP) (+ op text π) (1 (2 3) ()) -5 2.5)\n"
                           "(OP (1 +) (79 80) selector name)\n"
                           "  0: (OP (1 +) (79 80))\n"));
    m->streams[0] = saved_in;
    m->streams[1] = saved_out;
    assert(!fclose(input) && !fclose(output));
    m->data->len = 0;
}

static void check_op_source(const char *standard_library, const char *directory,
                              const char *core_path) {
    Machine m;
    machine_init(&m);
    assert(include_file(&m, core_path));
    assert(include_file(&m, standard_library));
    const char *program = "() (EXCEPTION) PUSH\nMISSING";
    assert(execute(&m, program, strlen(program), "sample.bo", 7));
    assert(m.data->len == 1 && is_list(m.data->items[0]));
    List *error = as_list(m.data->items[0]);
    Val missing = from_op(as_list(str_list("MISSING")));
    assert(error->len == 5);
    assert(val_equal(error->items[0], wu("Existence-Error")));
    assert(val_equal(error->items[1], wu("EXECUTE")));
    assert(val_equal(error->items[2], list_of1(list_of1(missing))));
    assert(val_equal(error->items[3], str_list("sample.bo")));
    assert(as_num(error->items[4]) == 8);
    m.data->len = 0;
    run(&m, "(drop 99) (EXCEPTION) PUSH 1 0 / 100");
    assert(m.data->len == 4 && as_num(m.data->items[0]) == 1);
    assert(as_num(m.data->items[1]) == 0 && as_num(m.data->items[2]) == 99);
    assert(as_num(m.data->items[3]) == 100);
    m.data->len = 0;
    run(&m, "(MISSING) (drop 42) catch 100");
    assert(m.data->len == 2 && as_num(m.data->items[0]) == 42 && as_num(m.data->items[1]) == 100);
    m.data->len = 0;
    run(&m, "(MISSING) (OTHER-MISSING) catch");
    assert(m.data->len == 2 && as_num(m.data->items[1]) == 99);
    m.data->len = 0;
    program = "1 )";
    assert(!execute(&m, program, strlen(program), "bad.bo", 7));
    assert(m.data->len == 1 && as_num(m.data->items[0]) == 99);
    assert(!strcmp(m.source, "stdin") && m.line == 1 && !m.ctl_len);
    m.data->len = 0;
    program = "(OTHER-MISSING) (EXCEPTION) PUSH MISSING";
    assert(!execute(&m, program, strlen(program), "handler.bo", 1));
    assert(m.data->len == 1 && is_list(m.data->items[0]));
    error = as_list(m.data->items[0]);
    assert(val_equal(error->items[2], list_of1(list_of1(missing))));
    m.data->len = 0;
    run(&m, "(EXCEPTION) POP drop");
    run(&m, "(EXCEPTION) POP drop");

    char inner[1024], outer[1024], bad[1024], source[4096];
    assert(snprintf(inner, sizeof inner, "%s/inner.bo", directory) < (int)sizeof inner);
    assert(snprintf(outer, sizeof outer, "%s/outer.bo", directory) < (int)sizeof outer);
    assert(snprintf(bad, sizeof bad, "%s/bad.bo", directory) < (int)sizeof bad);
    FILE *f = fopen(inner, "w");
    assert(f && fputs("(1 +) (SUCC) PUSH\n\nMISSING\n", f) >= 0 && !fclose(f));
    f = fopen(outer, "w");
    assert(f && fprintf(f, "\"%s\" include\n2 SUCC\n", inner) > 0 && !fclose(f));
    f = fopen(bad, "w");
    assert(f && fputs("\n(1\n", f) >= 0 && !fclose(f));
    assert(snprintf(source, sizeof source, "\"%s\" include", outer) < (int)sizeof source);
    run(&m, source);
    assert(m.data->len == 2 && is_list(m.data->items[0]));
    error = as_list(m.data->items[0]);
    assert(val_equal(error->items[0], wu("Existence-Error")));
    assert(val_equal(error->items[1], wu("EXECUTE")));
    assert(val_equal(error->items[2], list_of1(list_of1(missing))));
    assert(val_equal(error->items[3], str_list(inner)));
    assert(as_num(error->items[4]) == 3 && as_num(m.data->items[1]) == 3);
    m.data->len = 0;
    assert(snprintf(source, sizeof source, "\"%s\" included \"%s\" included",
                    outer, inner) < (int)sizeof source);
    run(&m, source);
    assert(m.data->len == 2 && as_num(m.data->items[0]) == 1 && as_num(m.data->items[1]) == 1);
    m.data->len = 0;
    assert(snprintf(source, sizeof source, "(\"%s\" include) () catch", bad)
           < (int)sizeof source);
    run(&m, source);
    assert(is_list(m.data->items[m.data->len - 1]));
    error = as_list(m.data->items[m.data->len - 1]);
    assert(val_equal(error->items[0], wu("Syntax-Error")));
    assert(val_equal(error->items[1], wu("INCLUDE")));
    List *data = as_list(error->items[2]);
    assert(data->len == 2 && as_num(data->items[1]) == 2);
}

int main(int argc, char **argv) {
    assert(argc == 4);
    check_selected_stack_invalidation(argv[2], argv[1], argv[3]);
    check_op_source(argv[1], argv[2], argv[3]);
    Machine m;
    machine_init(&m);
    check_no_initial_wrappers(&m);
    assert(include_file(&m, argv[3]));
    check_default_wrappers(&m);
    assert(include_file(&m, argv[1]));
    check_initial_specializations(&m);
    check_literal_stack_specializations(&m);
    run(&m, "(99) (+) PUSH (^) POP drop");
    run(&m, "(^) () catch");
    assert(m.data->len == 1 && is_list(m.data->items[0]));
    assert(val_equal(as_list(m.data->items[0])->items[0], wu("Existence-Error")));
    assert(val_equal(as_list(m.data->items[0])->items[2],
                     list_of1(list_of1(from_op(as_list(str_list("^")))))));
    m.data->len = 0;
    run(&m, "(() POW) (^) PUSH");
    run(&m, "+ (+) POP 1 2 +");
    assert(m.data->len == 3 && as_num(m.data->items[0]) == 99);
    assert(val_equal(m.data->items[1], list_of1(from_num(99))));
    assert(as_num(m.data->items[2]) == 3);
    m.data->len = 0;
    run(&m, "(over over =) (OP-EQ) PUSH (over over \\=) (OP-NE) PUSH "
            "(1 + 1 +) (OP-ADD) PUSH");

    Val a = from_op(as_list(str_list("OP")));
    Val b = from_op(as_list(str_list("OP")));
    Val c = from_op(as_list(str_list("op")));
    Val text = str_list("OP");
    assert(is_op(a) && !is_list(a) && !is_num(a));
    assert(a != b && val_equal(a, b) && val_hash(a) == val_hash(b));
    assert(!val_equal(a, c) && !val_equal(a, text));
    assert(val_equal(list_of1(a), list_of1(b)));
    assert(val_hash(list_of1(a)) == val_hash(list_of1(b)));
    assert(!val_equal(list_of1(a), list_of1(c)));
    assert(m.nroots + 4 <= m.roots_cap);
    m.roots[m.nroots++] = a;
    m.roots[m.nroots++] = b;
    m.roots[m.nroots++] = c;
    m.roots[m.nroots++] = text;
    check_op_render(&m);
    check_units(a);
    check_op_conversions();
    check_op_lowering();
    check_op_execution(&m);
    check_error_locations(&m);
    check_warmed_redefinition(&m);
    check_inline_limits(&m);
    check_active_inline_gc(&m);
    check_selector_cache(&m);
    check_sealed_invalidation(&m);
    check_warmed_control_redefinition(&m);
    check_warmed_wrapper_ifte(&m);
    check_warmed_apply_selectors(&m);
    check_unit_callbacks(&m);
    check_standard_library_operations(&m);

    m.data->cap = 16;
    m.data->items = realloc(m.data->items, m.data->cap * sizeof(Val));
    assert(m.data->items);
    m.data->items[0] = list_of1(a);
    m.data->items[1] = list_of1(b);
    m.data->items[2] = list_of1(c);
    m.data->items[3] = text;
    m.data->len = 4;
    m.nroots -= 4;
    gc_collect(&m);
    for (int i = 0; i < 10000; i++) (void)str_list("garbage");
    gc_collect(&m);
    a = as_list(m.data->items[0])->items[0];
    b = as_list(m.data->items[1])->items[0];
    c = as_list(m.data->items[2])->items[0];
    text = m.data->items[3];
    assert(val_equal(a, b) && !val_equal(a, c));
    assert(val_equal(from_list(as_op(a)), text));

    /* Each test uses distinct name allocations, including after code compilation. */
    check_equal(&m, a, b, 1);
    check_equal(&m, a, c, 0);
    check_equal(&m, a, text, 0);
    check_equal(&m, text, a, 0);
    for (int i = 0; i < 120; i++) {
        m.data->len = 1;
        m.data->items[0] = from_num(1);
        run(&m, "OP-ADD");
        assert(m.data->len == 1 && as_num(m.data->items[0]) == 3);
    }
    m.data->len = 1;
    m.data->items[0] = a;
    run(&m, "(OP-ADD) () catch");
    assert(m.data->len == 3 && m.data->items[0] == a && as_num(m.data->items[1]) == 1);
    assert(is_list(m.data->items[2]));
    assert(val_equal(as_list(m.data->items[2])->items[0], wu("Type-Error")));
    return 0;
}
