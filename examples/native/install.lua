local target = { kind = "bin", name = "counter-native" }
lito.install({
  artifacts = {{ target = target, directory = "bin" }},
  generated_files = {{ target = target, source = "public", destination = "app" }},
})
