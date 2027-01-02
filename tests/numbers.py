#!/usr/bin/env python3
"""Checks the numbers that are given out by hand in src: that no two of a family are the same, or lie outside its range.

Two branches can each take the next free number, and no merge conflict shows it. Where a list can give the numbers,
it does (`CELLS`, `FAULTS`, `REQUESTS`, `WANTED`); this is for the others. A constant that is in no family and not
known to be a size or a limit fails too, so that somebody decides what it is.
Usage: tests/numbers.py [DIRECTORY]."""
import glob, re, sys

def below(limit): return lambda n, _: n < limit
def cell(n, _): return n % 8 == 0 and n > 0

# Owners and views use the same object layout, so their offsets must be distinct.
WRAPPER_FIELDS = r'FILLED_(STORAGE|COUNT|POINTER|REACH)|VIEW_(TARGET|OFFSET|SIZE)'

# Name: which constants, what else must hold for each.
FAMILIES = {
    'tags': (r'TAG_\w+|CHARACTER', lambda n, _: n < 16 and n % 2),
    'pathname syntax': (r'DOT|SLASH|STAR|TILDE|BACKSLASH', lambda n, _: 32 < n < 127),
    'kinds of objects': (r'KIND_\w+', below(16)),
    'cells of a ratio': (r'RATIO_(TOP|BOTTOM)', cell),
    'cells of a complex number': (r'(REAL|IMAGINARY)_PART', cell),
    'cells of a function': (r'FUNCTION_(ENTRY|CAPTURES)', cell),
    'cells of a symbol': (r'SYMBOL_(NAME|FUNCTION|MACRO|FLAGS|VALUE)', lambda n, all: cell(n, all) and n <= all['SYMBOL_VALUES'] * 8),
    'cells of a structure': (r'STRUCTURE_(TYPE|SLOTS)', cell),
    'cells of a table': (r'TABLE_(TEST|COUNT|USED|INDEXED|STORE)', lambda n, all: cell(n, all) and n <= all['TABLE_VALUES'] * 8),
    'cells of a vector wrapper': (WRAPPER_FIELDS, lambda n, all: cell(n, all) and n <= all.get('WRAPPER_CELLS', 0) * 8),
    'cells of a bit vector': (r'RAW_(LENGTH|DATA)', lambda n, all: cell(n, all) and n <= 16),
    'raw array sub-tags': (r'RAW_(BITS|OCTETS)', below(8)),
    'cells of a record': (r'RECORD_(KIND|FIRST|SECOND)', lambda n, all: cell(n, all) and n < all['RECORD_WORDS'] * 8),
    'kinds of records': (r'RECORD_(?!KIND$|FIRST$|SECOND$|WORDS$)\w+', lambda n, _: n % 2 == 0),
    'flags of a symbol': (r'STANDARD|STANDARD_VARIABLE|KEYWORD|INTERNAL|LIBRARY_(FUNCTION|MACRO)|CALLS_\w+|ASKS_BY_NAME|SPECIAL|CONSTANT|HAS_GRAMMAR|NAMES_A_FORM',
                          lambda n, all: n & (n - 1) == 0 and 1 < n < 1 << all['OPERATOR_SHIFT']),
    'flags of a name in a package': (r'EXPORTED|SHADOWING', lambda n, all: n & (n - 1) == 0 and n <= all['ENTRY_BITS']),
    'packages': (r'COMMON_LISP|COMMON_LISP_USER|(?!THE_|KIND_)\w+_PACKAGE', below(4096)),
    'uses': (r'USE_(?!KIND$)\w+', lambda n, all: n <= all['USE_KIND']),
    'fixed constants': (r'CALLED_MACRO|CALLED_FORM|CALLED_IN|FAILING_DATUM', lambda n, all: n < all['FIXED_CONSTANTS']),
    'lists of a package': (r'(INTERNAL|EXTERNAL|INHERITED|SHADOWING|ALL)_SYMBOLS|(USED|USING|ALL|THE)_PACKAGES?|NICKNAMES', lambda n, _: n > 0 and n & (n - 1) == 0),
    'changes to a package': (r'USE|UNUSE|EXPORT|UNEXPORT|IMPORT|SHADOWING_IMPORT|SHADOW|UNINTERN|DELETE|RENAME|MAKE', below(11)),
    "places in SETTINGS": (r'PRINT_(ARRAY|BASE|CASE|CIRCLE|GENSYM|LENGTH|LEVEL|PRETTY|RADIX|READABLY)|READ_(BASE|EVAL|SUPPRESS)|READTABLE', below(19)),
    'system calls': (r'\w+_CALL', below(512)),
    'names without a number': (r'(SPECIAL|UNSET|MACRO|SYMBOL_MACRO|VARIABLE)_HERE', lambda n, _: n > 1 << 63),
    'outputs': (r'STANDARD_INPUT|STANDARD_OUTPUT|ERROR_OUTPUT|TERMINAL', lambda n, _: n in (0, 1, 2, 3)),
    'first words of an image': (r'IMAGE_(?!END$)\w+', lambda n, all: n <= all['IMAGE_RECORDS']),
    'first words of a definition in an image': (r'READY_\w+', lambda n, all: n <= all['READY_START']),
    'names in an image': (r'NAME_(STANDARD|INTERNAL|VARIABLE|KEYWORD|ARTERIAL|ASDF|UIOP|GRAY|MOP)', below(9)),
    'places in an image': (r'PLACE_(SYMBOL|CONSTANT|UNIT)', below(16)),
    'reasons to stop': (r'WANTS_\w+', below(256)),
    'opaque handle tags': (r'OPAQUE_TAG_(?!OFF$)\w+', lambda n, _: 0 < n < 16),
    'thread handle tags': (r'THREAD_TAG_\w+', lambda n, _: 0 < n < 16),
    'weak hash table modes': (r'WEAK_(KEY|VALUE|KEY_AND_VALUE|KEY_OR_VALUE)', lambda n, _: 1 <= n <= 4),
    'cells of a LOS node header': (r'LOS_(NEXT|MAP_LEN|OBJ_SIZE|MARK|MAGIC|CARDS_OFF|CARDS_LEN|DIRTY)', lambda n, all: n % 8 == 0 and n < all['LOS_HEADER_SIZE']),
}
# Sizes, limits, shifts, masks, and values that stand alone.
ALONE = r'''NOWHERE | COMPARED_CLOSELY | MINUS_ONE | SMALLEST_FIXNUM | PUSHED_HERE | MAX_\w+ | MOST_\w+ | FEWEST_\w+ | LARGEST_\w+ | DEEPEST_\w+ | HASHED_PARTS | \w+_BYTES | \w+_MARGIN | \w+_SHIFT | \w+_BITS | \w+_VALUES
    | PATHNAME_SLOTS | WRAPPER_CELLS | LIBRARY_STACK | OUTPUT_BUFFER | PARENTS | POLL_OUT | POLL_IN | POLL_ERR | POLL_HUP | POLL_NVAL | CLOCK_MONOTONIC | OUTPUT_FAILED | ACTION_FLAGS | HANDLER_FLAGS | SIGNAL_IGNORED | INTERRUPTED | WOULD_WAIT | PATIENCE | HANDLER_DATA | POLL_REQUEST | TIMER_\w+ | KILL_SIGNAL | BACKGROUND_WRITE | LIBRARY_HEAP | MOP_INIT_HEAP | COLLECT_AFTER | ST_COLLECT_AFTER | MT_NURSERY_PER_THREAD | MT_COLLECT_CAP | STRESS_\w+ | PAGE | PROT_\w+ | MADV_\w+ | NEAR_EXITS | FAR_EXITS | FLOAT_STUB_SLOTS | LEAF_STUB_SLOTS | FIXED_CONSTANTS | RECORD_WORDS | USE_KIND
    | BOX_VALUE | WEAK_TARGET | OPAQUE_TAG_OFF | OPAQUE_ID_OFF | OPAQUE_PTR_TAG_OFF | OPAQUE_PTR_DATA_OFF | TABLE_WEAK | EXIT_TARGET | STORE_ENTRIES | NO_\w+ | VALUES_LOST | ONE_VALUE | NOT_ASCII | SLOTS_APART | POSITION_STEP | TEXT_FRAMES
    | GENERIC_CAPTURES | FUNCALLABLE_CAPTURES | EXPANDER_NESTING | UNMADE | SINGLE_FLOAT | LAST_OWN_TYPE | LIBRARY_SLOTS | TEN | RANDOM_HALVES | NUMBERED | READ_ARGUMENTS | FIRST_PART | NOT_WHOLE | IMAGE_END | SHAPE_WORDS | UNIT_WORDS | DIRENT_NAME_OFFSET | STDIN_LIMIT | BLANK | LINE_END | CACHE_MAGIC | CACHE_HEAD | CACHE_STAMP | CACHE_TRUSTED | SYMBOL_MARK | SYMBOL_PINNED | MIN_SYMBOL_BLOCK
    | NET_\w+ | FFI_\w+ | CONST_PINNED | CONST_FREE | LOS_THRESHOLD | LOS_HEADER_SIZE | LOS_MAGIC_VAL | LOS_CARD_SIZE | LOS_MIN_VECTOR_LEN'''.replace('\n', '').replace(' ', '')

directory = sys.argv[1] if len(sys.argv) > 1 else sys.path[0] + '/../src'
numbers, where, wrong = {}, {}, []
for path in sorted(glob.glob(directory + '/*.blood')):
    if path.endswith('_tests.blood'): continue
    for n, line in enumerate(open(path), 1):
        m = re.match(r'(?:pub |priv )?const (\w+): [ui]\d+ = ([^/\n]+)', line)
        if not m or re.search(r'[a-z.]\w*\(', m[2]): continue  # what a function gives is not given out by hand
        where[m[1]] = f'{path.split("/")[-1]}:{n}'
        try: numbers[m[1]] = eval(m[2].replace('/', '//'), {}, numbers)
        except NameError: pass  # follows from what a function gives
families = 0
for family, (names, holds) in FAMILIES.items():
    members = [n for n in numbers if re.fullmatch(names, n)]
    if len(members) < 2: wrong.append(f'{family}: only {len(members)} found, has something been renamed?')
    if names == WRAPPER_FIELDS and len(members) != numbers.get('WRAPPER_CELLS'):
        wrong.append(f'{family}: WRAPPER_CELLS must match the {len(members)} field offsets')
    taken = {}
    for name in members:
        n = numbers[name]
        if not holds(n, numbers): wrong.append(f'{where[name]}: {name} = {n} is out of range for the {family}')
        if n in taken: wrong.append(f'{where[name]}: {name} = {n} is taken by {taken[n]}, {where[taken[n]]}')
        taken[n] = name
    families += len(members)
for name in numbers:
    if not re.fullmatch(ALONE, name) and not any(re.fullmatch(names, name) for names, _ in FAMILIES.values()):
        wrong.append(f'{where[name]}: {name} is new: say in tests/numbers.py what family of numbers it is of, or that it stands alone')
print('\n'.join(wrong + [f'{len(numbers)} numbers, {families} of them in {len(FAMILIES)} families, {len(wrong)} wrong']))
sys.exit(1 if wrong else 0)
