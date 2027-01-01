#include "StandardHeaders.h"

#include <array>

namespace symbols {
namespace {

struct Names {
    std::string_view header;
    std::string_view names; ///< With a space between them.
};

/// Also the namespaces in std.
constexpr std::array kStandard{
    Names{"algorithm", "adjacent_find all_of any_of binary_search clamp copy copy_backward copy_if copy_n count count_if equal "
                       "equal_range fill fill_n find find_end find_first_of find_if find_if_not for_each for_each_n generate "
                       "generate_n includes inplace_merge is_heap is_heap_until is_partitioned is_permutation is_sorted "
                       "is_sorted_until iter_swap lexicographical_compare lower_bound make_heap max max_element merge min "
                       "min_element minmax minmax_element mismatch move_backward next_permutation none_of nth_element "
                       "partial_sort partial_sort_copy partition partition_copy partition_point pop_heap prev_permutation "
                       "push_heap remove remove_copy remove_copy_if remove_if replace replace_copy replace_copy_if replace_if "
                       "reverse reverse_copy rotate rotate_copy sample search search_n set_difference set_intersection "
                       "set_symmetric_difference set_union shift_left shift_right shuffle sort sort_heap stable_partition "
                       "stable_sort swap_ranges transform unique unique_copy upper_bound"},
    Names{"any", "any any_cast bad_any_cast make_any"},
    Names{"array", "array to_array"},
    Names{"atomic", "atomic atomic_bool atomic_flag atomic_int atomic_ref atomic_thread_fence memory_order memory_order_acq_rel "
                    "memory_order_acquire memory_order_relaxed memory_order_release memory_order_seq_cst"},
    Names{"bit", "bit_cast bit_ceil bit_floor bit_width countl_one countl_zero countr_one countr_zero endian has_single_bit "
                 "popcount rotl rotr"},
    Names{"bitset", "bitset"},
    Names{"charconv", "chars_format from_chars to_chars"},
    Names{"chrono", "chrono"},
    Names{"compare", "partial_ordering strong_ordering weak_ordering"},
    Names{"complex", "complex"},
    Names{"concepts", "constructible_from convertible_to copyable default_initializable derived_from equality_comparable "
                      "floating_point integral invocable movable predicate regular same_as semiregular signed_integral "
                      "totally_ordered unsigned_integral"},
    Names{"condition_variable", "condition_variable condition_variable_any cv_status notify_all_at_thread_exit"},
    Names{"cstddef", "byte max_align_t nullptr_t ptrdiff_t size_t"},
    Names{"deque", "deque"},
    Names{"exception", "current_exception exception exception_ptr make_exception_ptr nested_exception rethrow_exception "
                       "rethrow_if_nested set_terminate terminate throw_with_nested uncaught_exceptions"},
    Names{"execution", "execution"},
    Names{"expected", "bad_expected_access expected unexpect unexpected"},
    Names{"filesystem", "filesystem"},
    Names{"format", "format format_args format_error format_to format_to_n formatted_size formatter make_format_args vformat"},
    Names{"forward_list", "forward_list"},
    Names{"fstream", "basic_fstream basic_ifstream basic_ofstream filebuf fstream ifstream ofstream wfstream wifstream wofstream"},
    Names{"functional", "bad_function_call bind bind_front bit_and bit_not bit_or bit_xor boyer_moore_searcher cref divides "
                        "equal_to function greater greater_equal hash identity invoke is_bind_expression less less_equal "
                        "logical_and logical_not logical_or mem_fn minus modulus move_only_function multiplies negate "
                        "not_equal_to not_fn placeholders plus ref reference_wrapper"},
    Names{"future", "async future future_error future_status launch packaged_task promise shared_future"},
    Names{"initializer_list", "initializer_list"},
    Names{"iomanip", "get_money get_time put_money put_time quoted resetiosflags setbase setfill setiosflags setprecision setw"},
    Names{"ios", "boolalpha dec defaultfloat fixed hex hexfloat ios ios_base left noboolalpha noshowbase noskipws oct right "
                 "scientific showbase showpoint showpos skipws streamoff streamsize uppercase"},
    Names{"iostream", "cerr cin clog cout wcerr wcin wclog wcout"},
    Names{"istream", "basic_iostream basic_istream iostream istream wistream ws"},
    Names{"iterator", "advance back_insert_iterator back_inserter begin bidirectional_iterator_tag cbegin cend crbegin crend data "
                      "distance empty end forward_iterator_tag front_inserter input_iterator_tag insert_iterator inserter "
                      "istream_iterator istreambuf_iterator iterator_traits make_move_iterator make_reverse_iterator "
                      "move_iterator next ostream_iterator ostreambuf_iterator output_iterator_tag prev "
                      "random_access_iterator_tag rbegin rend reverse_iterator size ssize"},
    Names{"limits", "float_denorm_style float_round_style numeric_limits"},
    Names{"list", "list"},
    Names{"locale", "codecvt collate ctype has_facet isalnum isalpha isdigit islower isspace isupper locale num_get num_put "
                    "numpunct tolower toupper use_facet wstring_convert"},
    Names{"map", "map multimap"},
    Names{"memory", "addressof align allocate_shared allocator allocator_arg allocator_traits auto_ptr bad_weak_ptr "
                    "const_pointer_cast construct_at default_delete destroy destroy_at dynamic_pointer_cast "
                    "enable_shared_from_this make_shared make_unique owner_less pointer_traits reinterpret_pointer_cast "
                    "shared_ptr static_pointer_cast to_address uninitialized_copy uninitialized_fill unique_ptr weak_ptr"},
    Names{"memory_resource", "pmr"},
    Names{"mutex", "adopt_lock call_once defer_lock lock lock_guard mutex once_flag recursive_mutex recursive_timed_mutex "
                   "scoped_lock timed_mutex try_lock try_to_lock unique_lock"},
    Names{"new", "align_val_t bad_alloc bad_array_new_length launder new_handler nothrow set_new_handler"},
    Names{"numbers", "numbers"},
    Names{"numeric", "accumulate adjacent_difference exclusive_scan gcd inclusive_scan inner_product iota lcm midpoint "
                     "partial_sum reduce transform_reduce"},
    Names{"optional", "bad_optional_access make_optional nullopt nullopt_t optional"},
    Names{"ostream", "basic_ostream endl ends flush ostream wostream"},
    Names{"print", "print println"},
    Names{"queue", "priority_queue queue"},
    Names{"random", "bernoulli_distribution binomial_distribution default_random_engine discrete_distribution "
                    "exponential_distribution minstd_rand mt19937 mt19937_64 normal_distribution poisson_distribution "
                    "random_device seed_seq uniform_int_distribution uniform_real_distribution"},
    Names{"ranges", "ranges views"},
    Names{"ratio", "centi giga kilo mega micro milli nano ratio"},
    Names{"regex", "cmatch cregex_iterator regex regex_constants regex_error regex_match regex_replace regex_search smatch "
                   "sregex_iterator sregex_token_iterator wregex wsmatch wsregex_iterator"},
    Names{"semaphore", "binary_semaphore counting_semaphore"},
    Names{"latch", "latch"},
    Names{"barrier", "barrier"},
    Names{"set", "multiset set"},
    Names{"shared_mutex", "shared_lock shared_mutex shared_timed_mutex"},
    Names{"source_location", "source_location"},
    Names{"span", "dynamic_extent span"},
    Names{"sstream", "basic_stringstream istringstream ostringstream stringbuf stringstream wistringstream wostringstream "
                     "wstringstream"},
    Names{"stack", "stack"},
    Names{"stdexcept", "domain_error invalid_argument length_error logic_error out_of_range overflow_error range_error "
                       "runtime_error underflow_error"},
    Names{"stop_token", "stop_callback stop_source stop_token"},
    Names{"streambuf", "basic_streambuf streambuf wstreambuf"},
    Names{"string", "basic_string char_traits getline stod stof stoi stol stold stoll stoul stoull string to_string to_wstring "
                    "u16string u32string u8string wstring"},
    Names{"string_view", "basic_string_view string_view u16string_view u32string_view u8string_view wstring_view"},
    Names{"system_error", "errc error_category error_code error_condition generic_category make_error_code system_category "
                          "system_error"},
    Names{"thread", "jthread this_thread thread"},
    Names{"tuple", "apply forward_as_tuple ignore make_from_tuple make_tuple tie tuple tuple_cat"},
    Names{"type_traits", "add_const add_pointer bool_constant common_type common_type_t conditional conditional_t conjunction "
                         "conjunction_v decay decay_t disjunction disjunction_v enable_if enable_if_t false_type "
                         "integral_constant invoke_result invoke_result_t is_arithmetic is_arithmetic_v is_array is_array_v "
                         "is_base_of is_base_of_v is_class is_class_v is_const is_const_v is_constant_evaluated "
                         "is_constructible is_constructible_v is_convertible is_convertible_v is_empty is_empty_v is_enum "
                         "is_enum_v is_floating_point is_floating_point_v is_function is_function_v is_integral is_integral_v "
                         "is_invocable is_invocable_r is_invocable_r_v is_invocable_v is_lvalue_reference "
                         "is_lvalue_reference_v is_nothrow_move_constructible is_nothrow_move_constructible_v is_pointer "
                         "is_pointer_v is_polymorphic is_polymorphic_v is_reference is_reference_v is_same is_same_v "
                         "is_signed is_signed_v is_standard_layout is_standard_layout_v is_trivially_copyable "
                         "is_trivially_copyable_v is_unsigned is_unsigned_v is_void is_void_v make_signed make_signed_t "
                         "make_unsigned make_unsigned_t negation negation_v remove_const remove_const_t remove_cv remove_cv_t "
                         "remove_cvref remove_cvref_t remove_pointer remove_pointer_t remove_reference remove_reference_t "
                         "true_type type_identity type_identity_t underlying_type underlying_type_t void_t"},
    Names{"typeindex", "type_index"},
    Names{"typeinfo", "bad_cast bad_typeid type_info"},
    Names{"unordered_map", "unordered_map unordered_multimap"},
    Names{"unordered_set", "unordered_multiset unordered_set"},
    Names{"utility", "as_const cmp_equal cmp_greater cmp_greater_equal cmp_less cmp_less_equal cmp_not_equal declval exchange "
                     "forward in_place in_place_t in_range index_sequence index_sequence_for integer_sequence make_index_sequence "
                     "make_pair move move_if_noexcept pair piecewise_construct swap to_underlying unreachable"},
    Names{"valarray", "valarray"},
    Names{"variant", "bad_variant_access get_if holds_alternative monostate variant variant_alternative variant_size visit"},
    Names{"vector", "vector"},
};

/// With and without "std::". Names that C++Builder has as well, such as those of its memory functions, are not ambiguous,
/// as what is included already comes first.
constexpr std::array kOfC{
    Names{"cassert", "assert"},
    Names{"cctype", "isalnum isalpha iscntrl isdigit isgraph islower isprint ispunct isspace isupper isxdigit tolower toupper"},
    Names{"cfloat", "DBL_DIG DBL_EPSILON DBL_MAX DBL_MIN FLT_EPSILON FLT_MAX FLT_MIN"},
    Names{"climits", "CHAR_BIT INT_MAX INT_MIN LLONG_MAX LLONG_MIN LONG_MAX LONG_MIN SHRT_MAX SHRT_MIN UINT_MAX ULLONG_MAX "
                     "ULONG_MAX USHRT_MAX"},
    Names{"cmath", "acos asin atan atan2 cbrt ceil cos cosh exp exp2 fabs floor fmax fmin fmod frexp hypot isfinite isinf isnan "
                   "ldexp llround log log10 log2 lround modf nearbyint pow remainder rint round signbit sin sinh sqrt tan tanh "
                   "trunc"},
    Names{"cstdarg", "va_arg va_copy va_end va_list va_start"},
    Names{"cstdint", "INT16_MAX INT32_MAX INT64_MAX INT8_MAX SIZE_MAX UINT16_MAX UINT32_MAX UINT64_MAX UINT8_MAX int16_t int32_t "
                     "int64_t int8_t intmax_t intptr_t uint16_t uint32_t uint64_t uint8_t uintmax_t uintptr_t"},
    Names{"cstdio", "FILE fclose feof ferror fflush fgets fopen fprintf fputs fread fscanf fseek ftell fwrite getchar printf "
                    "putchar puts snprintf sprintf sscanf vprintf vsnprintf"},
    Names{"cstdlib", "EXIT_FAILURE EXIT_SUCCESS abort abs atexit atof atoi atol atoll bsearch calloc div exit free getenv labs "
                     "malloc mbstowcs qsort rand realloc srand strtod strtof strtol strtoll strtoul strtoull system wcstombs"},
    Names{"cstring", "memchr memcmp memcpy memmove memset strcat strchr strcmp strcpy strcspn strlen strncat strncmp strncpy "
                     "strpbrk strrchr strspn strstr strtok"},
    Names{"ctime", "asctime clock clock_t ctime difftime gmtime localtime mktime strftime time_t tm"},
    Names{"cwchar", "swprintf wcscat wcschr wcscmp wcscpy wcslen wcsncmp wcsncpy wcsrchr wcsstr wcstod wcstol wcstoul wmemcpy "
                    "wmemset wprintf"},
    Names{"csignal", "raise signal"},
};

template <size_t Count>
std::string_view HeaderIn(const std::array<Names, Count>& list, std::string_view name)
{
    for (const Names& names : list) {
        for (size_t at = names.names.find(name); at != std::string_view::npos; at = names.names.find(name, at + 1)) {
            const size_t end = at + name.size();
            if ((at == 0 || names.names[at - 1] == ' ') && (end == names.names.size() || names.names[end] == ' ')) {
                return names.header;
            }
        }
    }
    return {};
}

} // namespace

std::string_view StandardHeader(std::string_view name, std::string_view qualifier, bool open)
{
    constexpr std::string_view kStd = "std::";
    if (name.empty()) {
        return {};
    }
    if (qualifier.starts_with(kStd)) { // the namespace tells more, but the algorithms are not in <ranges>
        qualifier.remove_prefix(kStd.size());
        if (qualifier == "ranges") {
            if (const std::string_view header = HeaderIn(kStandard, name); header == "algorithm" || header == "iterator") {
                return header;
            }
        }
        return HeaderIn(kStandard, qualifier.substr(0, qualifier.find("::")));
    }
    if (qualifier == "std" || (qualifier.empty() && open)) {
        if (const std::string_view header = HeaderIn(kStandard, name); !header.empty()) {
            return header;
        }
    }
    return qualifier.empty() || qualifier == "std" ? HeaderIn(kOfC, name) : std::string_view();
}

} // namespace symbols
