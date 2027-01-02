#!/usr/bin/env python3
"""Every store of a value into an object that a program can already reach must go through set_cell, or emit_set in generated code:
a collector that keeps generations apart has to know of it. Usage: tests/stores.py [DIRECTORY], the one that has src.
Any other store must fit a line below that says why it is none of these. A line that no store needs any more is a failure too.
This reads text: it knows store, store_imm, a write through a MutPtr and an operation of the assembler on memory."""
import glob,os,re,sys
top=sys.argv[1] if len(sys.argv)>1 else os.path.dirname(os.path.abspath(__file__))+'/..'
RULES=[  # file, function and target as regular expressions, and what is there
 ('object','store','.*','the store itself'),
 ('object','set_cell','at','the one way into an object'),
 ('compile','emit_set','cell','the one way into an object, in generated code'),
 ('collect','.*','.*','the collector'),
 ('object','set_flags','.*','a symbol: the collector visits every one each time'),
 ('compile|exits','.*',r'symbol_value\(.*','a symbol, given a value of its own for a while, or the old one again'),
 ('.*','.*',r'constant_at\(.*','the table of constants, which the collector visits each time'),
 ('heap','add_constant','at','the table of constants'),
 ('heap','ctx_set','.*','the context'),
 ('.*','.*',r'field\(.*|value_cell\(.*|x64\.at_index\(CONTEXT.*','the context'),
 ('.*','.*',r'variable_slot\(.*|slot\(.*|record_word\(.*|x64\.at_index\(\.Rsp.*|record( \+ .*)?','the stack'),
 ('exits','.*',r'target|value|list|x64\.at\(\.R10, RECORD_SECOND.*','the stack'),
 ('handlers','error_found','at','the stack'),
 ('.*','.*',r'exit_target\(.*','the address of a record, no value'),
 ('.*','.*',r'x64\.at\(ALLOC.*','an object being made'),
 ('compile','emit_closure','cell','an object being made'),
 ('compile','emit_make_vector_fast|emit_make_string_fast',r'x64\.at\(\.(Rcx, -8|Rsi, 0|Rdi, 0)\)','an object being made'),
 ('compile','gen_handler_case_stack',r'x64\.at\(\.(Rsp|R10), .*','stack-allocated handler-case frame'),
 ('compile','emit_double_dotimes_sse2',r'x64\.at\(\.(Rsp|Rax), .*','stack slots or raw unboxed IEEE double payload in private KIND_NUMBER box'),
 ('conditions','new_condition','.*','an object being made'),
 ('entries','new_environment','.*','an object being made'),
 ('entries','call_worker_reader_callback',r'args_buf( \+ (8|16))?','scratch buffer outside the heap for worker reader callback arguments'),
 ('heap','alloc_object|alloc_string|new_function|cons|new_string|new_symbol_unlocked|alloc_symbol_space_bytes|los_map_and_link|los_alloc_raw|los_alloc_vector|los_mark_all_cards|los_mark_card_for_object|los_sweep','.*','an object being made'),
 ('image','copy_object',r'to \+ i \* 8','an object being made'),
 ('ready_cache','cached_image',r'.*\(name.*','a C path buffer in mapped memory'),
 ('functions','make_generic','at','the header of a function just made, no value'),
 ('functions','make_funcallable','at','the header of a funcallable instance just made, no value'),
 ('ratios','ratio_object',r'at \+ RATIO_(TOP|BOTTOM)','an object being made'),
 ('complex','pair_object',r'at \+ (REAL_PART|IMAGINARY_PART|24)','an object being made'),
 ('floats','double_object',r'at \+ 8','an object being made'),
 ('standard','fixed_double',r'at( \+ 8)?','an object being made'),
 ('structures','structure_request',r'at \+ i \* 8','an object being made'),
 ('structures','define_structure',r'rt\.ctx \+ PARENTS.*','the context'),
 ('packages','add_package',r'at( \+ 8)?','an object being made'),
 ('heap','Rt.new','symbol_space.*','an object being made'),
 ('object','write_bytes','.*','characters'),
 ('requests','.*',r'out .*|w\.at','characters of a string being made'),
 ('requests','format_store_u32|format_copy_str',r'std\.ffi\.MutPtr\.from_raw<u32>\(at\)\.write\(v\)|dst \+ i \* 4','characters of a string being made'),
 ('requests','format_five',r'at( \+ size - 8)?','header and tail padding of a string being made'),
 ('tree','read_inline_format_5',r'(ops_at|kw_at) \+ .*','an object being made'),
 ('requests','answer','at','bytes for the system, outside the heap'),
 ('input','poll_fd','.*','bytes for the system, outside the heap'),
 ('files','put_cstr|file_write_request|file_write_byte_request|file_write_bytes_request|homedir_request|clock_usec_request|getenv_request','.*','bytes for the system, outside the heap'),
 ('output','put_byte|has_room_to_write','.*','bytes for the system, outside the heap'),
 ('signals','signal_stub',r'x64\.at\(\.R8, CTX_WAITING.*','the context'),
 ('signals','handle_signals','own.*|data.*','an action for the system, outside the heap'),
 ('output','fixed_structure','at.*','an object being made'),
 ('random','random_state','at.*','an object being made'),
 ('random','keep_generator','at.*','numbers, never addresses'),
 ('tables','store_slot',r'.*MutPtr\.from_raw<u32>\(at\)\.write\(v\).*','the 32-bit index of a table, which holds no values'),
 ('tables','fill_index_entries|table_request',r'index \+ i \* 8','the index of a table, which holds no values'),
 ('tables','alloc_store',r'at \+ STORE_ENTRIES \+ i \* 8','a weak store being made'),
 ('tables','alloc_store_grow_copy',r'at|p( \+ \d+)?|to_base \+ i \* 8','a store being made'),
 ('tables','new_table',r'at - TAG_OBJECT \+ TABLE_WEAK','a weak table weakness tag being initialized'),
 ('compile','emit_put_entry',r'object_cell\(\.R8, TABLE_(INDEXED|USED)\)|.*object_cell\(\.R8, TABLE_COUNT\), 2\)','a number in a table, never an address'),
 ('compile','emit_call_limit_check',r'.*CTX_CALLS_LEFT.*','the context'),
 ('asm','call_check_stub',r'.*CTX_CALLS_LEFT.*','the context'),
 ('integers','integer_of','at.*','an object being made'),
 ('integers','new_integer_short','at.*','an object being made'),
 ('vectors','new_vector|vector_from','at.*','an object being made'),
 ('bits','alloc_bits|alloc_octets','at.*','an object being made'),
 ('bits','bits_request',r'bits_word.*|v_at \+ RAW_LENGTH','bits, which are no value'),
 ('bits','set_bit','bits_word.*','bits, which are no value'),
 ('bits','set_octet|octets_request','.*','bytes of an octet vector, which are no value'),
 ('filled','filled_request',r'at.*|dst \+ i|.*dst \+ i.*|v_at \+ RAW_LENGTH','an object being made'),
 ('vectors','new_filled_string','at .*','characters of a string being made'),
 ('weak','new_weak_pointer',r'at \+ WEAK_TARGET','an object being made'),
 ('weak','update_weak_pointers',r'wp_at \+ WEAK_TARGET','the collector'),
 ('weak','update_weak_tables',r'entries\.(key|value)_at\(i\)|table - TAG_OBJECT \+ TABLE_(COUNT|INDEXED)','the collector'),
 ('net','net_put_cstr|net_clear_err|net_put_data','.*','bytes for the system, outside the heap'),
 ('net','net_make_byte_vector',r'at \+ 8 \+ i \* 8','an object being made'),
 ('net','net_request',r'vec_at \+ 8 \+ i \* 8|std\.ffi\.MutPtr\.from_raw<i64>\(databuf \+ k \* 8\)\.write\(val\)','an object being made or scratch buffer outside the heap'),
 ('ffi','ffi_clear_err|ffi_put_cstr|ffi_alloc_cstr|ffi_request|ffi_callback_dispatch_inner','.*','bytes for the system, outside the heap'),
 ('ffi','ffi_make_ptr_with_tag',r'at \+ (OPAQUE_PTR_TAG_OFF|OPAQUE_PTR_DATA_OFF|24)','an object being made'),
 ('compile|exits','.*',r'x64\.at_index\((tmp2|\.Rsi|\.R11|\.R10), (tmp1|\.Rdx|\.R10|\.Rsi), \.Eight, 0\)','per-thread TLS dynamic binding array'),
 ('heap','add_constant',r'rt\.shared_const_addr','shared constant count outside the heap'),
 ('threads','set_sym_value',r'tls \+ idx \* 8','per-thread TLS dynamic binding array'),
 ('threads','sync_thread_roots',r'held_base \+ i \* 8|at( \+ (8|16))?','per-thread root snapshot outside the heap'),
 ('threads','make_handle_obj',r'at \+ (BOX_VALUE|OPAQUE_TAG_OFF|OPAQUE_ID_OFF)','an object being made'),
 ('threads','thread_request',r'obj - TAG_OBJECT \+ OPAQUE_ID_OFF','raw thread id on newly created opaque handle'),
 ('threads','stw_collect',r't_tls \+ i \* 8','the collector'),
 ('threads','name_to_scratch',r'.*','bytes for the system, outside the heap'),
 ('threads','run_worker_thread',r'val_buf( \+ i \* 8)?|.*msg_buf.*','scratch buffer outside the heap for worker exit values and error message'),
 ('packages','write_pkg_name_scratch',r'.*','bytes for the system, outside the heap'),
 ('packages','sync_pkg_to_shared',r'uses_dst \+ i \* 8','scratch array outside the heap for syncing package uses'),
 ('packages','package_request',r'sym_out','scratch slot outside the heap for symbol lookup output'),
 ('packages',r'intern_in|print_symbol_from',r'sym_out','scratch slot outside the heap for worker symbol lookup output'),
 ('reader','read_prefixed',r'sym_out','scratch slot outside the heap for worker symbol lookup output'),
 ('conditions','write_u64_scratch',r'dst \+ i \* 8','scratch array outside the heap for syncing condition metadata'),
]
def target(s):
    """The first argument of the call that `s` goes on with."""
    depth=0
    for i,c in enumerate(s):
        if c in '([{': depth+=1
        elif c in ')]}':
            if depth==0: return s[:i].strip()
            depth-=1
        elif c==',' and depth==0: return s[:i].strip()
    return s.strip()
def stores():
    for path in sorted(glob.glob(top+'/src/*.blood')):
        file=os.path.basename(path)[:-6]
        if file.endswith('_tests'): continue
        function=''
        for number,line in enumerate(open(path),1):
            line=re.sub(r'(^|\s)//.*','',line.rstrip('\n'))
            m=re.match(r'\s*(?:@\S+(?:\([^)]*\))?\s+)*(?:pub )?(?:priv )?fn ([\w.]+)',line)
            if m: function=m[1]
            for m in re.finditer(r'(?<!fn )(?<!\w)(?:store|store_imm)\(',line): yield file,function,number,target(line[m.end():])
            if 'MutPtr' in line and '.write(' in line: yield file,function,number,line.strip()
            if 'alu_mem_imm(' in line and '.Cmp' not in line: yield file,function,number,line.strip()
used,bad,count=set(),0,0
for file,function,number,at in stores():
    count+=1
    fits=[i for i,(f,n,t,_) in enumerate(RULES) if re.fullmatch(f,file) and re.fullmatch(n,function) and re.fullmatch(t,at)]
    used.update(fits[:1])
    if not fits: bad+=1; print(f'FAIL: src/{file}.blood:{number}: {function} stores to {at} past set_cell and emit_set')
for i,r in enumerate(RULES):
    if i not in used: bad+=1; print(f'FAIL: nothing needs this line any more: {r}')
# Without this the check would pass on sources it cannot read.
if count<50: bad+=1; print(f'FAIL: only {count} stores found')
print(f'stores: {count} outside set_cell and emit_set, {bad} wrong')
sys.exit(bad>0)
