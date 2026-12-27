using System;
using System.Drawing;

namespace LITEXPARTICLES;

internal class Particle
{
	private static Random _random = new Random();

	public PointF Position { get; set; }

	public PointF TargetPosition { get; set; }

	public float Speed { get; set; }

	public float Size { get; set; }

	public float Radius { get; set; }

	public float Rotation { get; set; }

	public Particle(Size screenSize)
	{
		Position = new PointF(0f, 0f);
		TargetPosition = new PointF(_random.Next(screenSize.Width), screenSize.Height * 2);
		Speed = 1 + _random.Next(25);
		Size = _random.Next(8);
		Radius = _random.Next(4);
		Rotation = 0f;
	}

	public void Update(Size screenSize, float deltaTime)
	{
		if (Position.X == 0f || Position.Y == 0f)
		{
			Position = new PointF(_random.Next(screenSize.Width + 1), 15f);
			Speed = 1 + _random.Next(25);
			Radius = _random.Next(4);
			Size = _random.Next(8);
			TargetPosition = new PointF(_random.Next(screenSize.Width), screenSize.Height * 2);
		}
		Position = Lerp(Position, TargetPosition, deltaTime * (Speed / 60f));
		Rotation += deltaTime;
		if (Position.Y > (float)screenSize.Height)
		{
			Position = new PointF(0f, 0f);
			Rotation = 0f;
		}
	}

	private PointF Lerp(PointF start, PointF end, float t)
	{
		return new PointF(start.X + (end.X - start.X) * t, start.Y + (end.Y - start.Y) * t);
	}
}
