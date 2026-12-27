using System.Collections.Generic;
using System.Drawing;
using System.Windows.Forms;

namespace LITEXPARTICLES;

internal class ParticlesBy_By
{
	private const int ParticleCount = 30;

	public List<Particle> Particles { get; private set; } = new List<Particle>();


	public ParticlesBy_By()
	{
		InitializeParticles();
	}

	private void InitializeParticles()
	{
		Size size = Screen.PrimaryScreen.Bounds.Size;
		for (int i = 0; i < 30; i++)
		{
			Particles.Add(new Particle(size));
		}
	}

	public void UpdateParticles()
	{
		Size size = Screen.PrimaryScreen.Bounds.Size;
		float deltaTime = 1f / 60f;
		foreach (Particle particle in Particles)
		{
			particle.Update(size, deltaTime);
		}
	}
}
