fn main() {
    // AAudio is in Android 8 and later; the app's oldest is 8.1.
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("android") {
        println!("cargo:rustc-cdylib-link-arg=--target=aarch64-linux-android27");
    }
}
