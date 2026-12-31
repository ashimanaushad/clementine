fn main() {
    let code = match clementine::ui::run() {
        Ok(true) => 130,
        Ok(false) => 0,
        Err(error) => {
            eprintln!("clementine: error: {error}");
            1
        }
    };
    std::process::exit(code);
}
