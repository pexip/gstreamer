benchmarks = [
  'caps',
  'capsnego',
  'complexity',
  'controller',
  'init',
  'mass-elements',
  'gstpollstress',
  'gstpoolstress',
  'gstclockstress',
  'gstbufferstress',
]

# needs the pad push and chain hooks: the scheduling category
if tracer_hooks and not get_option('tracer_hooks_disabled').contains('scheduling')
  benchmarks += ['tracerdispatch']
endif

foreach b : benchmarks
  executable(b, '@0@.c'.format(b),
    c_args : gst_c_args,
    dependencies : [gst_dep, gst_controller_dep, gmodule_dep],
    )
endforeach
