"""Extract production startup bodies; hardware boundaries are explicit host stubs."""
def function(text, name, result='void'):
    start = text.index(result+' '+name+'(')
    at = text.index('{', start)+1
    depth = 1
    while depth:
        depth += (text[at] == '{')-(text[at] == '}')
        at += 1
    return text[start:at]

def extract(repo, out):
    text = (repo/'config/glyph/common/src/config.cpp').read_text()
    names = [('time_boot_stage','void'),('draw_recovery_page','void'),('show_boot_stage','void'),('enter_recovery_configurator','void'),
             ('MigrateBootLegacyConfiguration','bool'),('setup','void')]
    out.write_text('\n'.join(function(text,n,t) for n,t in names)+'\n')
    # Production routing and selectors, with the physical backend constructors
    # and receiver supplied by the test. Keep file operations out of this probe.
    backend = (repo / 'HAL/pico/src/comms/backend_init.cpp').read_text()
    phase = backend[backend.index('struct BackendInputs'):backend.index('__attribute__((noinline)) size_t FinishBackendPhase')]
    selectors = backend[backend.index('backend_config_selector_t get_backend_config_default ='):
                        backend.index('primary_backend_initializer_t init_primary_backend_default =')]
    (out.parent / 'extracted_backend.inc').write_text(phase + selectors)
