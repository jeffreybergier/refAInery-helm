# iPhone chat keyboard motion

The MESS and FLOOR chat composer, native editor, Send button, toolbar and conversation follow UIKit's keyboard when it appears, changes height or hides. The field grows from its compact height during opening and returns to that size during dismissal, even though editing ends immediately. Keep control hits aligned with paint. The header and SDL coordinate system stay fixed.

Queue a send immediately. When the keyboard closes on a send, reveal the new bubble relative to the moving composer on the keyboard's timing; acceptance still animates independently. Preserve bottom pinning and avoid moving readers to the latest message. Handle duplicate notifications, interrupted transitions, zero duration and missing timing samples. Leave desktop, non-chat editors and ordinary bubble timing unchanged. Stop scheduling frames once settled.

Check deterministic SDL frames with `SDL_VIDEODRIVER=dummy build/render-loop-test --keyboard-motion`, then `make -j4 test analyze`, `podman compose run --rm ios-preview` and `podman compose run --rm wasm-preview`. Use a disposable iOS session for keyboard interaction, never a personal device.
