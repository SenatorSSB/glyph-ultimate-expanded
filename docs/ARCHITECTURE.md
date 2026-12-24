# How inputs reach a controller report

The Mk6 loads a compiled profile from flash, binds it to a connection and
evaluates it once per input sample. Configuration changes and gameplay run
in separate sessions.

| Stage | Implementation | Check when debugging |
| --- | --- | --- |
| Startup | [Mk6 setup](../config/glyph/common/src/config.cpp), [ProfileStore](../HAL/pico/src/core/ProfileStore.cpp) | Config and the profile store must agree on the active incarnation. An incomplete save can force recovery. |
| Selection | [Profile selection](../src/core/profile_selection.cpp), [mode dispatch](../src/core/mode_selection.cpp) | Check the selected row, the current connection and the stored profile ID. A display name alone cannot identify a program. |
| Binding | [Ultimate::SetConfig](../src/modes/Ultimate.cpp) | Check the engine selector, schema, ABI, published native view and preprocessing fingerprint. An unavailable native engine returns neutral output. |
| Evaluation | [Communication backend](../src/core/CommunicationBackend.cpp), [bundle evaluator](../src/modes/UltimateBundleEvaluator.inc) | Trace original and remapped inputs, chosen bundles, four axis policies and winning effects in [frame order](architecture/ULTIMATE_NATIVE_ABI3.md#frame-contract). |
| Report | [Receiver backends](../HAL/pico/src/comms) | Compare the evaluator output with the receiver's button and axis encoding. |

## Related references

- [Profile representations](PROFILE_SYSTEM.md) and [schema sources](../schema/haybox/README.md)
- [Configurator transfer and recovery](WHOLE_SET.md)
- [Runtime identity and XInput observation](runtime_config/identity.md)
- [Memory limits and regression checks](../DEVELOPERS.md)
