class Zircon < Formula
  desc "Preview, inspect and package websites from your terminal"
  homepage "https://github.com/erson/zircon"
  license "MIT"
  head "https://github.com/erson/zircon.git", branch: "main"

  depends_on "python@3.14"

  def install
    system "make", "CC=#{ENV.cc}"
    system "make", "completions"
    bin.install "bin/zircon", "bin/zircon-tools"
    bash_completion.install "bin/completions/zircon.bash" => "zircon"
    zsh_completion.install "bin/completions/_zircon"
    fish_completion.install "bin/completions/zircon.fish"
    (pkgshare/"www").install Dir["www/*"]
  end

  test do
    system bin/"zircon", "check", "--root", pkgshare/"www"
    (testpath/"site/index.html").write "<title>Preview</title>"
    system bin/"zircon", "doctor", testpath/"site"
  end
end
