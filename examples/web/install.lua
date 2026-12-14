lito.install({
  generated_files = {{
    target = { kind = "bin", name = "counter-web" },
    source = "public",
    destination = "app",
  }},
})
