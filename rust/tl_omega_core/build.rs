use std::{env, fs, path::PathBuf};

// Read only numeric initializers from the two generated headers. No C code
// or native linkage enters the reference library.
fn numbers(header: &str, name: &str, count: usize) -> Vec<i64> {
    let body = header
        .split_once(name)
        .unwrap()
        .1
        .split_once('=')
        .unwrap()
        .1
        .split_once(';')
        .unwrap()
        .0;
    let data = body.replace("INT64_C", "").replace("UINT32_C", "");
    let values: Vec<_> = data
        .split(|c: char| !c.is_ascii_digit() && c != '-')
        .filter(|s| !s.is_empty())
        .map(|s| s.parse().unwrap())
        .collect();
    assert_eq!(values.len(), count, "initializer changed: {name}");
    values
}
fn main() {
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    let header = |name: &str| {
        let path = format!("../../primitives/{name}.h");
        println!("cargo:rerun-if-changed={path}");
        fs::read_to_string(path).unwrap()
    };
    let h = header("generated_contracts");
    let c = header("compatibility_table");
    let rows = |v: &[i64], width| format!("{:?}", v.chunks_exact(width).collect::<Vec<_>>());
    let mut code = format!(
        "const H:[[i64;4];12]={};\nconst SAFE:Poly={:?};\nstatic PRIMS:[Primitive;12]=[",
        rows(&numbers(&h, "TL_H_MATRIX", 48), 4),
        numbers(&h, "TL_SAFE_POLYTOPE", 12)
    );
    for (id, v) in numbers(&h, "TL_PRIMITIVE_CONTRACTS", 12 * 89)
        .as_chunks::<89>()
        .0
        .iter()
        .enumerate()
    {
        assert_eq!(v[0], id as i64);
        code += &format!(
            "Primitive{{terminal:{},requires_clearance:{},min_ticks:{},max_ticks:{},wcet:{},mask:{},poly:{},occ:Rect({},{},{},{})}},",
            v[1] != 0,
            v[2] != 0,
            v[3],
            v[5],
            v[6],
            v[7],
            rows(&v[9..81], 12),
            v[85],
            v[86],
            v[87],
            v[88]
        );
    }
    code += "];\nconst COMPAT:[[[u8;12];12];3]=[";
    for name in ["TL_COMPAT_WINDOW", "TL_COMPAT_TIMEOUT", "TL_COMPAT_RUPTURE"] {
        code += &rows(&numbers(&c, name, 144), 12);
        code += ",";
    }
    let v = numbers(&c, "TL_FARKAS_WITNESSES", 150);
    code+=&format!("];\npub const WITNESSES:[Witness;1]=[Witness{{from:{},to:{},kind:{},reserved:[0;3],lambda:{}}}];",v[0],v[1],v[2],rows(&v[6..],12));
    fs::write(out.join("tables.rs"), code).unwrap();

    // Cargo adds OUT_DIR to the test DLL search path. Only the integration
    // test declares a native link dependency.
    if env::var("TARGET").unwrap() == "x86_64-pc-windows-msvc" {
        for ext in ["lib", "dll"] {
            let file = format!("tl_omega.{ext}");
            let path = format!("../../build/{file}");
            println!("cargo:rerun-if-changed={path}");
            if std::path::Path::new(&path).exists() {
                fs::copy(path, out.join(file)).unwrap();
            }
        }
        println!("cargo:rustc-link-search=native={}", out.display());
    }
}
