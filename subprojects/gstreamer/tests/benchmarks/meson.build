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

# needs the tracer hooks of the pads to be there
if tracer_hooks
  benchmarks += ['tracerdispatch']
endif

foreach b : benchmarks
  executable(b, '@0@.c'.format(b),
    c_args : gst_c_args,
    dependencies : [gst_dep, gst_controller_dep, gmodule_dep],
    )
endforeach
